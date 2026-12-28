// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>
#include <limits>

#include <rex/types.h>
#include <rex/xenos/state.h>

namespace rex::gpu::vulkan {

// For a wrapped EDRAM tile index n and positive source pitch d, the upward
// rounding in ceil(2^shift / d) adds less than n / 2^shift to n / d.
// This is less than 1 / d, so the truncated quotient is exact. The full
// product fits in 32 bits even at pitch 1.
inline constexpr u32 kTransferPitchReciprocalShift =
    xenos::kEDRAMBaseTilesBits + xenos::kEDRAMPitchTilesBits;
inline constexpr u32 kTransferPitchReciprocalScale = u32{1} << kTransferPitchReciprocalShift;
static_assert(u64{xenos::kEDRAMTileCount - 1} * kTransferPitchReciprocalScale <=
              std::numeric_limits<u32>::max());

inline constexpr auto kTransferPitchReciprocal = [] {
  std::array<u32, u32{1} << xenos::kEDRAMPitchTilesBits> reciprocals{};
  for (u32 pitch = 1; pitch < reciprocals.size(); ++pitch) {
    reciprocals[pitch] = (kTransferPitchReciprocalScale + pitch - 1) / pitch;
  }
  return reciprocals;
}();

}  // namespace rex::gpu::vulkan
