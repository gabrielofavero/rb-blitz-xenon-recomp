// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <bit>
#include <cstdint>
#include <vulkan/vulkan_core.h>

namespace rex::gpu::vulkan {

// An ordinary dynamic rendering instance can omit stores only for attachments
// that no recorded draw can write. Keep depth and stencil coupled because the
// backend uses a combined image (separate aspect access isn't guaranteed).
struct DrawAttachmentStoreStats {
  uint32_t color_total = 0;
  uint32_t depth_stencil_total = 0;
  uint32_t color_eligible = 0;
  uint32_t depth_stencil_eligible = 0;
  uint32_t color_omitted = 0;
  uint32_t depth_stencil_omitted = 0;
};

class DrawAttachmentStores {
 public:
  static constexpr uint32_t kColorSlots = 4;
  static constexpr uint32_t kColorMask = (1u << kColorSlots) - 1;
  static constexpr uint32_t kDepthStencilBit = 1u << kColorSlots;

  bool Tracking() const { return tracking_; }
  bool Active() const { return remaining_ != 0; }
  void Reset() { *this = {}; }
  void Invalidate() { remaining_ = 0; }

  void Begin(const VkRenderingInfo& info, bool omit_stores) {
    Reset();
    if (info.colorAttachmentCount > kColorSlots ||
        (info.colorAttachmentCount && !info.pColorAttachments)) {
      return;
    }
    tracking_ = true;
    omit_stores_ = omit_stores;
    for (uint32_t i = 0; i < info.colorAttachmentCount; ++i) {
      if (info.pColorAttachments[i].imageView != VK_NULL_HANDLE) {
        ++stats_.color_total;
        remaining_ |= 1u << i;
      }
    }
    const auto* depth = info.pDepthAttachment;
    const auto* stencil = info.pStencilAttachment;
    if ((depth && depth->imageView != VK_NULL_HANDLE) ||
        (stencil && stencil->imageView != VK_NULL_HANDLE)) {
      ++stats_.depth_stencil_total;
      remaining_ |= kDepthStencilBit;
    }
    if (info.pNext || info.flags || info.layerCount != 1 || info.viewMask ||
        (remaining_ & kDepthStencilBit &&
         (!depth || !stencil || depth->imageView == VK_NULL_HANDLE ||
          depth->imageView != stencil->imageView || !IsLoadStore(*depth) ||
          !IsLoadStore(*stencil)))) {
      Invalidate();
      return;
    }
    for (uint32_t i = 0; i < info.colorAttachmentCount; ++i) {
      const auto& attachment = info.pColorAttachments[i];
      if (attachment.imageView == VK_NULL_HANDLE) continue;
      if (!IsLoadStore(attachment) ||
          (depth && depth->imageView == attachment.imageView) ||
          (stencil && stencil->imageView == attachment.imageView)) {
        Invalidate();
        return;
      }
      for (uint32_t j = 0; j < i; ++j) {
        if (info.pColorAttachments[j].imageView == attachment.imageView) {
          Invalidate();
          return;
        }
      }
    }
  }

  void IncludeWrites(uint32_t may_write) {
    if (!Active()) return;
    observed_draw_ = true;
    remaining_ &= ~may_write;
  }

  // The caller supplies the copies of the same begin attachments from the
  // deferred stream. Unknown/no draws or transfer reuse leave all stores alone.
  DrawAttachmentStoreStats Finish(uint32_t color_count, VkRenderingAttachmentInfo* colors,
                                  VkRenderingAttachmentInfo* depth,
                                  VkRenderingAttachmentInfo* stencil) {
    if (observed_draw_) {
      stats_.color_eligible = std::popcount(remaining_ & kColorMask);
      stats_.depth_stencil_eligible = bool(remaining_ & kDepthStencilBit);
      if (omit_stores_) {
        for (uint32_t i = 0; i < color_count; ++i) {
          if (remaining_ & (1u << i)) colors[i].storeOp = VK_ATTACHMENT_STORE_OP_NONE;
        }
        if (remaining_ & kDepthStencilBit) {
          depth->storeOp = VK_ATTACHMENT_STORE_OP_NONE;
          stencil->storeOp = VK_ATTACHMENT_STORE_OP_NONE;
        }
        stats_.color_omitted = stats_.color_eligible;
        stats_.depth_stencil_omitted = stats_.depth_stencil_eligible;
      }
    }
    const auto stats = stats_;
    Reset();
    return stats;
  }

 private:
  static bool IsLoadStore(const VkRenderingAttachmentInfo& info) {
    return info.sType == VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO && !info.pNext &&
           info.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD && info.storeOp == VK_ATTACHMENT_STORE_OP_STORE &&
           info.resolveMode == VK_RESOLVE_MODE_NONE && info.resolveImageView == VK_NULL_HANDLE;
  }

  DrawAttachmentStoreStats stats_{};
  uint32_t remaining_ = 0;
  bool tracking_ = false;
  bool observed_draw_ = false;
  bool omit_stores_ = false;
};

}  // namespace rex::gpu::vulkan
