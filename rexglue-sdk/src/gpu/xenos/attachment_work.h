#pragma once

#include <array>
#include <string_view>

#include <rex/logging/log_category.h>
#include <rex/types.h>
#include <rex/xenos/state.h>

namespace rex::gpu {

// Logical destination coverage, expressed in guest-format bytes at draw scale.
// Physical traffic depends on host formats, compression and render-pass behavior.
struct AttachmentWork {
  struct Owner {
    u32 base_tiles;
    u32 pitch_tiles;
    u32 format;
    u32 guest_samples;
    bool is_depth;
    u64 transfer_bytes = 0;
    u64 clear_bytes = 0;
    u64 depth_snapshot_bytes = 0;
    u64 prefix_copy_bytes = 0;
    u64 stencil_zero_transfer_bytes = 0;
    u32 transfer_draws = 0;
    u32 stencil_draws = 0;
    u32 pass_starts = 0;
    u64 pass_pixels = 0;
  };

  std::array<Owner, 1 + xenos::kMaxColorRenderTargets> owners{};

  u32 OwnerCount() const {
    u32 count = 0;
    for (const auto& owner : owners) {
      count += Recorded(owner);
    }
    return count;
  }

  void Log(std::string_view backend, u64 frame, u64 submission, u32 span, u32 count) const {
    for (u32 slot = 0; slot < owners.size(); ++slot) {
      const auto& owner = owners[slot];
      if (!Recorded(owner)) continue;
      REXGPU_INFO(
          "gpu_timing_attachment: backend={} frame={} submission={} span={} owners={} slot={} "
          "base_tiles={} pitch_tiles={} format={} guest_samples={} depth={} "
          "transfer_bytes={} clear_bytes={} depth_snapshot_bytes={} prefix_copy_bytes={} "
          "transfer_draws={} stencil_draws={} pass_starts={} pass_pixels={} stencil_zero_transfer_bytes={}",
          backend, frame, submission, span, count, slot, owner.base_tiles, owner.pitch_tiles,
          owner.format, owner.guest_samples, u32(owner.is_depth), owner.transfer_bytes,
          owner.clear_bytes, owner.depth_snapshot_bytes, owner.prefix_copy_bytes,
          owner.transfer_draws, owner.stencil_draws, owner.pass_starts, owner.pass_pixels,
          owner.stencil_zero_transfer_bytes);
    }
  }

 private:
  static bool Recorded(const Owner& owner) {
    return owner.transfer_draws || owner.stencil_draws || owner.clear_bytes ||
           owner.depth_snapshot_bytes || owner.prefix_copy_bytes || owner.pass_starts;
  }
};

}  // namespace rex::gpu
