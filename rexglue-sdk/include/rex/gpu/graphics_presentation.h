#pragma once

#include <cstddef>
#include <vector>
#include <rex/module.h>
#include <rex/types.h>

namespace rex::gpu {
/** Owned RGBX bytes of the guest output, before host scaling and overlays. */
struct CaptureImage {
  u32 width = 0;
  u32 height = 0;
  size_t stride = 0;
  std::vector<u8> data;
};

struct PresentationState {
  u64 guest_output_refresh = 0; /**< Active images published to the output mailbox. */
  u64 successful_ui_present = 0; /**< Images presented from the UI paint path. */
  u64 presented_geometry_version = 0; /**< Tagged guest image presented at its drawable size. */
  bool resolution_allocation_failed = false; /**< Latched until the next title attachment. */
};

/** Optional output observation, available while the graphics module is connected.
 * Calls never expose a backend object. Capture waits for GPU completion and may fail when
 * output is absent, unavailable or lost; callers must not use it as a per-frame pacing signal.
 */
REX_DECLARE_INTERFACE(IGraphicsPresentation, 3)
  [[nodiscard]] virtual PresentationState GetPresentationState() const = 0;
  [[nodiscard]] virtual bool CaptureGuestOutput(CaptureImage& image) = 0;
};

struct GuestOutputPreparation {
  u32 width = 0, height = 0;
  u32 guest_width = 0, guest_height = 0;
  u32 tile_width = 0, tile_height = 0;
  u32 previous_guest_width = 0, previous_guest_height = 0;
  u32 previous_tile_width = 0, previous_tile_height = 0;
  u64 attachment_budget_bytes = 0;
};

enum class GuestOutputPreparationState { kUnavailable, kPending, kReady, kFailed };

/** Prepares replacement graphics resources while the current guest output keeps updating. */
REX_DECLARE_INTERFACE(IGraphicsOutputPreparation, 3)
  /** Starts allocation off the render thread. A zero extent cancels preparation. */
  virtual void RequestGuestOutputPreparation(const GuestOutputPreparation& request) = 0;
  /** A ready result with claim=true makes the staged resources available to the new frame.
   * Use claim=false to observe readiness while the old frame is still rendering. */
  virtual GuestOutputPreparationState ClaimGuestOutputPreparation(bool claim = true) = 0;
};
}  // namespace rex::gpu
