#pragma once

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>

#include <rex/gpu/graphics_resize_memory.h>

namespace rex::gpu::vulkan {

class VulkanResizeMemory {
 public:
  enum class Allocation {
    kRenderTarget,
    kScaledResolve,
    kMailbox,
  };

  ResizeMemoryState Snapshot() const {
    std::lock_guard lock(mutex_);
    return state_;
  }

  void Allocate(Allocation kind, u64 bytes) {
    std::lock_guard lock(mutex_);
    auto [live, retired] = GetTotals(kind);
    live += bytes;
    if (kind == Allocation::kScaledResolve) {
      state_.largest_active_scaled_resolve_bytes =
          std::max(state_.largest_active_scaled_resolve_bytes, bytes);
    }
  }

  void Retire(Allocation kind, u64 bytes, u64 largest_active_scaled_resolve = 0) {
    std::lock_guard lock(mutex_);
    auto [live, retired] = GetTotals(kind);
    live -= bytes;
    retired += bytes;
    if (kind == Allocation::kScaledResolve) {
      state_.largest_active_scaled_resolve_bytes = largest_active_scaled_resolve;
    }
  }

  void Free(Allocation kind, u64 bytes, bool was_retired) {
    if (!bytes) return;
    std::lock_guard lock(mutex_);
    auto [live, retired] = GetTotals(kind);
    if (was_retired) {
      retired -= bytes;
      ++state_.retirement_sequence;
    } else {
      live -= bytes;
      if (kind == Allocation::kScaledResolve && !live) {
        state_.largest_active_scaled_resolve_bytes = 0;
      }
    }
  }

  void SetScaledResolveLimit(u64 bytes) {
    std::lock_guard lock(mutex_);
    state_.scaled_resolve_limit_bytes = bytes;
  }

  void BeginCommandProcessor() {
    std::lock_guard lock(mutex_);
    submission_base_ = state_.submitted_submission;
    state_.guest_frontbuffer_width = 0;
    state_.guest_frontbuffer_height = 0;
    state_.frontbuffer_size_submission = 0;
    state_.frontbuffer_geometry_version = 0;
  }

  void Submitted(u64 submission) {
    std::lock_guard lock(mutex_);
    state_.submitted_submission = submission_base_ + submission;
  }

  void Completed(u64 submission) {
    std::lock_guard lock(mutex_);
    state_.completed_submission = submission_base_ + submission;
  }

  void SubmitFrontbufferSize(u32 width, u32 height, u64 submission, u64 geometry_version = 0) {
    if (!width || !height) return;
    std::lock_guard lock(mutex_);
    if (state_.guest_frontbuffer_width == width && state_.guest_frontbuffer_height == height &&
        state_.frontbuffer_geometry_version == geometry_version) {
      return;
    }
    state_.guest_frontbuffer_width = width;
    state_.guest_frontbuffer_height = height;
    state_.frontbuffer_geometry_version = geometry_version;
    state_.frontbuffer_size_submission = submission_base_ + submission;
  }

 private:
  std::pair<u64&, u64&> GetTotals(Allocation kind) {
    switch (kind) {
      case Allocation::kRenderTarget:
        return {state_.render_target_bytes, state_.retired_render_target_bytes};
      case Allocation::kScaledResolve:
        return {state_.scaled_resolve_bytes, state_.retired_scaled_resolve_bytes};
      case Allocation::kMailbox:
        return {state_.mailbox_bytes, state_.retired_mailbox_bytes};
    }
    std::unreachable();
  }

  mutable std::mutex mutex_;
  ResizeMemoryState state_{.available = true};
  u64 submission_base_ = 0;
};

/** Publishes the selected device to the Vulkan provider's optional module interface. */
void SetActiveVulkanResizeMemory(const std::shared_ptr<VulkanResizeMemory>& memory);

}  // namespace rex::gpu::vulkan
