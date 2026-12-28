// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>

namespace rex::gpu {

// Bound a non-exact CPU write watch by aligned page groups and the nearest
// GPU-owned pages outside the write. Both boundaries stay in their original
// 64-page flag blocks. Exact write notifications bypass this calculation.
inline std::pair<uint32_t, uint32_t> ExpandCpuWriteWatchBounds(
    uint32_t first, uint32_t last, uint64_t gpu_owned_first, uint64_t gpu_owned_last,
    uint32_t group_pages) {
  const uint32_t group_mask = group_pages - 1;
  uint32_t expanded_first = first & ~group_mask;
  uint32_t expanded_last = last | group_mask;
  const uint32_t first_offset = first & 63;
  const uint32_t last_offset = last & 63;
  if (first_offset) {
    gpu_owned_first &= (uint64_t(1) << first_offset) - 1;
    expanded_first = std::max(expanded_first, first - first_offset + 64 -
        uint32_t(std::countl_zero(gpu_owned_first)));
  }
  if (last_offset != 63) {
    gpu_owned_last &= ~((uint64_t(1) << (last_offset + 1)) - 1);
    expanded_last = std::min(expanded_last, last - last_offset +
        uint32_t(std::countr_zero(gpu_owned_last)) - 1);
  }
  return {expanded_first, expanded_last};
}

}  // namespace rex::gpu
