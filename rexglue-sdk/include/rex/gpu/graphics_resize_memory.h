#pragma once

#include <rex/module.h>
#include <rex/types.h>

namespace rex::gpu {

/** Dedicated Vulkan backing owned by the iOS renderer, in allocation bytes.
 * Each live total excludes its retired total. Mailbox images are counted once
 * through the last GPU and paint reference. OS swapchain memory is separate.
 */
struct ResizeMemoryState {
  bool available = false;
  u64 render_target_bytes = 0;
  u64 retired_render_target_bytes = 0;
  u64 scaled_resolve_bytes = 0;
  u64 retired_scaled_resolve_bytes = 0;
  u64 mailbox_bytes = 0;
  u64 retired_mailbox_bytes = 0;
  u64 largest_active_scaled_resolve_bytes = 0;
  u64 scaled_resolve_limit_bytes = 0; /**< Zero without a segmented backing limit. */
  u64 retirement_sequence = 0;        /**< Increases as retired allocations are freed. */
  u64 submitted_submission = 0;
  u64 completed_submission = 0;
  u32 guest_frontbuffer_width = 0;    /**< Raw dimensions of the current guest swap size. */
  u32 guest_frontbuffer_height = 0;
  u64 frontbuffer_size_submission = 0; /**< First submitted mailbox write for this size and geometry. */
  u64 frontbuffer_geometry_version = 0;
};

/** Optional iOS Vulkan observation. Reads return a synchronized snapshot without GPU waits.
 * Sequence and submission values are scoped to the active Vulkan device.
 */
REX_DECLARE_INTERFACE(IGraphicsResizeMemory, 2)
  [[nodiscard]] virtual ResizeMemoryState GetResizeMemoryState() const = 0;
};

}  // namespace rex::gpu
