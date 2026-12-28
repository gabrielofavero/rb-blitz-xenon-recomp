// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <limits>

#include <rex/types.h>
#include <rex/xenos/state.h>

namespace rex::gpu {

// The tile end is relative to the owner, before wrapping in guest EDRAM.
constexpr u32 CompactAttachmentOwnerHeight(
    u32 tile_end, u32 pitch_tiles, xenos::MSAASamples msaa = xenos::MSAASamples::k1X) {
  const u32 tile_height = xenos::kEDRAMTileHeightSamples >>
                          static_cast<u32>(msaa >= xenos::MSAASamples::k2X);
  return ((tile_end + pitch_tiles - 1) / pitch_tiles) * tile_height;
}

// Initial 128-row classes avoid allocation changes for small extent variations.
// Backends may promote to full height or grow in the same row classes.
constexpr u32 CompactAttachmentHeight(u32 logical_height, u32 required_height,
                                      u32 current_height = 0, bool promote_to_full = true) {
  if (current_height && (promote_to_full || required_height <= current_height)) {
    return required_height > current_height ? logical_height : current_height;
  }
  constexpr u32 kRowClass = 128;
  required_height = std::clamp(required_height, 1u, logical_height);
  return std::min(logical_height, ((required_height + kRowClass - 1) / kRowClass) * kRowClass);
}

// Predict a replacement from the current guest frame. Full-height surfaces
// keep the new EDRAM bound, while compact targets keep their row classes.
constexpr u32 ResizeAttachmentHeight(u32 current_height, u32 current_limit, u32 next_limit,
                                     u32 current_viewport, u32 next_viewport) {
  if (!current_viewport || current_height >= current_limit) return next_limit;
  const auto projected = current_height == CompactAttachmentHeight(current_limit, current_viewport)
      ? next_viewport
      : static_cast<u32>(std::min<u64>(next_limit,
          (u64(current_height) * next_viewport + current_viewport - 1) / current_viewport));
  return CompactAttachmentHeight(next_limit, projected);
}

// Filled, XY-clipped triangles are bounded by the actual Vulkan viewport.
// Reserve a guest row for rounding at the viewport edge and helper fragments.
constexpr u32 ClippedViewportHeight(u32 host_y, u32 host_height, u32 scale_y) {
  const u64 host_end = u64(host_y) + host_height;
  return static_cast<u32>(std::min<u64>((host_end + scale_y - 1) / scale_y + 1,
                                       std::numeric_limits<u32>::max()));
}

// The physical extent is always in guest pixels so this also applies to scaled draws.
constexpr u32 AttachmentDrawHeight(u32 scissor_top, u32 scissor_height, u32 logical_height) {
  return static_cast<u32>(std::min(u64(scissor_top) + scissor_height, u64(logical_height)));
}

}  // namespace rex::gpu
