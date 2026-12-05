// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace rb_blitz::diag::framerate_probe {

struct IOSSwapCadence {
  std::size_t sample_count = 0;
  double p95_ms = 0;
  double longest_ms = 0;
  bool continuous = false;
};

// Present sequences are process-wide and monotonic. The caller serializes resets,
// writers and readers so each interval can use its sequence as the ring index.
class IOSSwapCadenceHistory {
 public:
  void Reset(uint64_t sequence) { last_discontinuity_ = sequence; }

  void Record(uint64_t sequence, uint32_t interval_us) {
    intervals_[sequence % intervals_.size()] = interval_us;
  }

  IOSSwapCadence Read(uint64_t cursor, uint64_t sequence) const {
    if (cursor < last_discontinuity_ || sequence < cursor ||
        sequence - cursor > intervals_.size()) return {};

    // The first interval can start before the caller opened its sample window.
    if (sequence - cursor <= 1) return {.continuous = true};
    const auto count = static_cast<std::size_t>(sequence - cursor - 1);
    decltype(intervals_) ordered;
    for (std::size_t i = 0; i < count; ++i)
      ordered[i] = intervals_[(cursor + 2 + i) % intervals_.size()];

    const auto end = ordered.begin() + static_cast<std::ptrdiff_t>(count);
    const auto p95 = ordered.begin() + static_cast<std::ptrdiff_t>((95 * count + 99) / 100 - 1);
    std::nth_element(ordered.begin(), p95, end);
    return {count, *p95 / 1000.0, *std::max_element(ordered.begin(), end) / 1000.0, true};
  }

 private:
  std::array<uint32_t, 512> intervals_{};
  uint64_t last_discontinuity_ = 0;
};

}  // namespace rb_blitz::diag::framerate_probe
