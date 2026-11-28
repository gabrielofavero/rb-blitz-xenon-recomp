// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>

namespace rb_blitz::settings {

enum class MobileSongRoute { kUnknown, kGameplay, kPause, kResults, kSelection, kAbandoned };

struct MobileSongObservationState {
  uint64_t attempt_id = 0;
  bool sample_active = false;
  uint64_t completed_attempt = 0;
  uint64_t abandoned_attempt = 0;
};

// Consume ordered, coherent native observations. Gameplay needs a native load
// generation. Results must be a verified stable completion route. Transitional
// or unclassified screens suspend sampling until a verified route returns.
class MobileSongObservationLifecycle {
 public:
  MobileSongObservationState Observe(uint64_t native_load_generation, MobileSongRoute route) {
    MobileSongObservationState result;
    if (native_load_generation < native_generation_) return result;
    if (native_load_generation > native_generation_) {
      native_generation_ = native_load_generation;
      result.abandoned_attempt = Stop();
      attempt_ = native_load_generation;
      // Loading may begin while the previous stable results or selection
      // still owns the frame. Require a later observation of that terminal route.
      if (route == MobileSongRoute::kResults || route == MobileSongRoute::kSelection) {
        result.attempt_id = attempt_;
        return result;
      }
    }
    if (!attempt_) return result;

    switch (route) {
      case MobileSongRoute::kGameplay:
        reached_gameplay_ = true;
        result.sample_active = true;
        break;
      case MobileSongRoute::kResults:
        if (reached_gameplay_) result.completed_attempt = Stop();
        else result.abandoned_attempt = Stop();
        break;
      case MobileSongRoute::kSelection:
      case MobileSongRoute::kAbandoned: {
        const auto retired = Stop();
        if (!result.abandoned_attempt) result.abandoned_attempt = retired;
        break;
      }
      case MobileSongRoute::kUnknown:
      case MobileSongRoute::kPause:
        break;
    }
    result.attempt_id = attempt_;
    return result;
  }

  // A foreground return can occur mid-song. Discard the interrupted attempt
  // and consume the latest load generation so the partial run stays ineligible.
  uint64_t Invalidate(uint64_t native_load_generation) {
    native_generation_ = std::max(native_generation_, native_load_generation);
    return Stop();
  }

 private:
  uint64_t Stop() {
    reached_gameplay_ = false;
    return std::exchange(attempt_, 0);
  }

  uint64_t native_generation_ = 0;
  uint64_t attempt_ = 0;
  bool reached_gameplay_ = false;
};

}  // namespace rb_blitz::settings
