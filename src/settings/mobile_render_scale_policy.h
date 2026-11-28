// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace rb_blitz::settings {

enum class MobileRenderScaleMode { kManual, kQuality, kPerformance };

constexpr MobileRenderScaleMode ParseMobileRenderScaleMode(std::string_view token) {
  if (token == "quality") return MobileRenderScaleMode::kQuality;
  if (token == "performance") return MobileRenderScaleMode::kPerformance;
  return MobileRenderScaleMode::kManual;
}

constexpr std::string_view MobileRenderScaleModeToken(MobileRenderScaleMode mode) {
  switch (mode) {
    case MobileRenderScaleMode::kQuality: return "quality";
    case MobileRenderScaleMode::kPerformance: return "performance";
    case MobileRenderScaleMode::kManual: return "manual";
  }
  return "manual";
}

enum class MobileScaleContext { kInterface, kGameplay };
enum class MobileScaleThermal { kUnknown, kNominal, kFair, kSerious, kCritical };
enum class MobileScaleMemory { kUnknown, kSufficient, kPressure };
enum class MobileScaleReason { kHeadroom, kGpuPressure, kThermal, kMemoryPressure };

struct MobileScaleSafety {
  MobileScaleThermal thermal = MobileScaleThermal::kUnknown;
  MobileScaleMemory memory = MobileScaleMemory::kUnknown;
  bool transient_fits = false;
};

struct MobileScaleObservation {
  uint64_t generation = 0;
  int tier = 0;
  unsigned active_samples = 0;
  unsigned missed_deadlines = 0;
  double gpu_p95_ms = 0;
  double delivered_p95_ms = 0;
  double delivered_p99_ms = 0;
  bool completed = false;
  // Set only for correlated, validated GPU timings and delivered frame intervals.
  bool measurements_valid = false;
};

struct MobileScaleProposal {
  int tier = 0;
  MobileScaleReason reason = MobileScaleReason::kHeadroom;
};

// One controller per context and startup capacity. Offers are in increasing
// quality order. The caller samples active frames, decides eligible native
// boundaries, and acknowledges application after the backend/guest replacement.
class MobileScaleController {
 public:
  explicit MobileScaleController(MobileScaleContext context = MobileScaleContext::kInterface)
      : context_(context) {}

  MobileScaleController(MobileScaleContext context, std::vector<int> tiers,
                        int current_tier, uint64_t generation)
      : context_(context) {
    Reset(std::move(tiers), current_tier, generation);
  }

  void Reset(std::vector<int> tiers, int current_tier, uint64_t generation) {
    tiers_ = std::move(tiers);
    refused_.assign(tiers_.size(), false);
    applied_tier_ = current_tier;
    pending_.reset();
    cooldown_ = 0;
    evidence_mode_ = MobileRenderScaleMode::kManual;
    generation_ = generation;
    observation_closed_ = true;
    ClearEvidence();
  }

  // Pause and resume retain the same generation. A new attempt or menu window
  // advances it, leaving evidence from earlier completed observations intact.
  void BeginObservation(uint64_t generation) {
    if (generation <= generation_) return;
    generation_ = generation;
    observation_closed_ = false;
  }

  void ResetEvidence(uint64_t generation) {
    generation_ = std::max(generation_, generation);
    observation_closed_ = true;
    ClearEvidence();
  }

  void Observe(MobileRenderScaleMode mode, const MobileScaleObservation& observation,
               MobileScaleSafety safety) {
    if (observation_closed_ || observation.generation != generation_ ||
        observation.tier != applied_tier_) return;
    observation_closed_ = true;
    UseMode(mode);
    if (mode == MobileRenderScaleMode::kManual) return;

    const auto limits = TimingLimits(mode);
    if (!observation.measurements_valid || observation.active_samples < limits.min_samples ||
        observation.missed_deadlines > observation.active_samples ||
        !std::isfinite(observation.gpu_p95_ms) || observation.gpu_p95_ms <= 0 ||
        !std::isfinite(observation.delivered_p95_ms) || observation.delivered_p95_ms <= 0 ||
        !std::isfinite(observation.delivered_p99_ms) ||
        observation.delivered_p99_ms < observation.delivered_p95_ms) {
      if (observation.completed) ClearEvidence();
      return;
    }

    const double missed_fraction = double(observation.missed_deadlines) / observation.active_samples;
    if (observation.gpu_p95_ms >= limits.gpu_pressure_ms && missed_fraction >= 0.03 &&
        observation.delivered_p95_ms > 17.5) {
      gpu_pressure_ = true;
      headroom_run_ = 0;
      return;
    }
    if (!observation.completed) return;
    gpu_pressure_ = false;
    if (!HasSafetyHeadroom(safety) || observation.gpu_p95_ms > limits.gpu_headroom_ms ||
        observation.delivered_p95_ms > 17.5 ||
        observation.delivered_p99_ms > limits.delivery_headroom_p99_ms ||
        missed_fraction > limits.max_missed_fraction) {
      headroom_run_ = 0;
      return;
    }
    if (cooldown_ != 0) {
      --cooldown_;
    } else if (headroom_run_ < limits.required_windows) {
      ++headroom_run_;
    }
  }

  // Call on entry to a stable route. The transient estimate must include the
  // current and proposed allocations and resources awaiting GPU retirement.
  std::optional<MobileScaleProposal> AtBoundary(MobileRenderScaleMode mode,
                                               MobileScaleSafety safety) {
    UseMode(mode);
    if (mode == MobileRenderScaleMode::kManual || pending_) return {};
    if (!HasSafetyHeadroom(safety)) headroom_run_ = 0;
    if (!safety.transient_fits) return {};
    const auto current = std::find(tiers_.begin(), tiers_.end(), applied_tier_);
    if (current == tiers_.end()) return {};
    const auto index = static_cast<std::size_t>(current - tiers_.begin());

    if (safety.memory == MobileScaleMemory::kPressure)
      return Lower(index, MobileScaleReason::kMemoryPressure);
    if (safety.thermal >= MobileScaleThermal::kSerious)
      return Lower(index, MobileScaleReason::kThermal);
    if (gpu_pressure_) return Lower(index, MobileScaleReason::kGpuPressure);

    if (HasConfirmedHeadroom() && index + 1 < tiers_.size() && !refused_[index + 1]) {
      pending_ = MobileScaleProposal{tiers_[index + 1], MobileScaleReason::kHeadroom};
      return pending_;
    }
    return {};
  }

  bool ConfirmApplied(int tier, uint64_t generation) {
    if (!pending_ || pending_->tier != tier || generation < generation_) return false;
    if (pending_->reason != MobileScaleReason::kHeadroom) cooldown_ = kCooldownWindows;
    applied_tier_ = tier;
    pending_.reset();
    ResetEvidence(generation);
    return true;
  }

  bool Reject(int tier) {
    if (!pending_ || pending_->tier != tier) return false;
    const auto index = static_cast<std::size_t>(std::find(tiers_.begin(), tiers_.end(), tier) -
                                                tiers_.begin());
    refused_[index] = true;
    if (pending_->reason == MobileScaleReason::kHeadroom) {
      cooldown_ = kCooldownWindows;
      headroom_run_ = 0;
    }
    pending_.reset();
    return true;
  }

  void Defer(int tier) {
    // A reservation can be released before submitting a replacement.
    if (pending_ && pending_->tier == tier) pending_.reset();
  }

  int applied_tier() const { return applied_tier_; }

  bool HasConfirmedHeadroom() const {
    return evidence_mode_ != MobileRenderScaleMode::kManual && cooldown_ == 0 &&
           headroom_run_ >= TimingLimits(evidence_mode_).required_windows;
  }

 private:
  struct Limits {
    unsigned min_samples;
    unsigned required_windows;
    double gpu_headroom_ms;
    double gpu_pressure_ms;
    double delivery_headroom_p99_ms;
    double max_missed_fraction;
  };

  // The margins are provisional until deliveries and GPU attribution have been
  // validated on the device/backend. Unvalidated observations cannot use them.
  Limits TimingLimits(MobileRenderScaleMode mode) const {
    if (context_ == MobileScaleContext::kInterface) return {120, 2, 12.5, 15.5, 20.0, 0.01};
    if (mode == MobileRenderScaleMode::kPerformance) return {900, 3, 10.5, 14.25, 18.5, 0.005};
    return {900, 2, 12.5, 15.0, 20.0, 0.01};
  }

  static bool HasSafetyHeadroom(MobileScaleSafety safety) {
    return safety.thermal == MobileScaleThermal::kNominal &&
           safety.memory == MobileScaleMemory::kSufficient;
  }

  std::optional<MobileScaleProposal> Lower(std::size_t index, MobileScaleReason reason) {
    for (std::size_t lower = index; lower > 0; --lower) {
      if (!refused_[lower - 1]) {
        pending_ = MobileScaleProposal{tiers_[lower - 1], reason};
        return pending_;
      }
    }
    return {};
  }

  void ClearEvidence() {
    headroom_run_ = 0;
    gpu_pressure_ = false;
  }

  void UseMode(MobileRenderScaleMode mode) {
    if (mode == evidence_mode_) return;
    if (context_ == MobileScaleContext::kGameplay || mode == MobileRenderScaleMode::kManual ||
        evidence_mode_ == MobileRenderScaleMode::kManual) ClearEvidence();
    evidence_mode_ = mode;
  }

  static constexpr unsigned kCooldownWindows = 2;
  MobileScaleContext context_;
  std::vector<int> tiers_;
  std::vector<bool> refused_;
  int applied_tier_ = 0;
  uint64_t generation_ = 0;
  bool observation_closed_ = true;
  MobileRenderScaleMode evidence_mode_ = MobileRenderScaleMode::kManual;
  unsigned headroom_run_ = 0;
  unsigned cooldown_ = 0;
  bool gpu_pressure_ = false;
  std::optional<MobileScaleProposal> pending_;
};

}  // namespace rb_blitz::settings
