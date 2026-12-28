// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <vulkan/vulkan_core.h>

namespace rex::gpu::vulkan {

inline bool RenderAreaContains(const VkRect2D& area, const VkRect2D& rect) {
  return rect.offset.x >= area.offset.x && rect.offset.y >= area.offset.y &&
         int64_t(rect.offset.x) + rect.extent.width <= int64_t(area.offset.x) + area.extent.width &&
         int64_t(rect.offset.y) + rect.extent.height <= int64_t(area.offset.y) + area.extent.height;
}

class TransferRenderArea {
 public:
  explicit TransferRenderArea(VkExtent2D extent) : full_{{0, 0}, extent} {}

  void Include(const VkRect2D& rect) {
    if (!rect.extent.width || !rect.extent.height) {
      return;
    }
    if (!RenderAreaContains(full_, rect)) {
      bounds_ = full_;
      return;
    }
    if (!bounds_.extent.width) {
      bounds_ = rect;
      return;
    }
    const auto right = std::max(uint32_t(bounds_.offset.x) + bounds_.extent.width,
                                uint32_t(rect.offset.x) + rect.extent.width);
    const auto bottom = std::max(uint32_t(bounds_.offset.y) + bounds_.extent.height,
                                 uint32_t(rect.offset.y) + rect.extent.height);
    bounds_.offset.x = std::min(bounds_.offset.x, rect.offset.x);
    bounds_.offset.y = std::min(bounds_.offset.y, rect.offset.y);
    bounds_.extent.width = right - uint32_t(bounds_.offset.x);
    bounds_.extent.height = bottom - uint32_t(bounds_.offset.y);
  }

  VkRect2D Get(VkExtent2D granularity) const {
    if (!bounds_.extent.width) {
      return full_;
    }
    VkRect2D result;
    AlignAxis(bounds_.offset.x, bounds_.extent.width, full_.extent.width, granularity.width,
              result.offset.x, result.extent.width);
    AlignAxis(bounds_.offset.y, bounds_.extent.height, full_.extent.height, granularity.height,
              result.offset.y, result.extent.height);
    return result;
  }

 private:
  static void AlignAxis(int32_t offset, uint32_t size, uint32_t limit, uint32_t granularity,
                        int32_t& aligned_offset, uint32_t& aligned_size) {
    granularity = std::max(granularity, 1u);
    const auto begin = uint32_t(offset) / granularity * granularity;
    const auto end = (uint64_t(offset) + size + granularity - 1) / granularity * granularity;
    aligned_offset = int32_t(begin);
    aligned_size = uint32_t(std::min(end, uint64_t(limit))) - begin;
  }

  VkRect2D full_;
  VkRect2D bounds_{};
};

// Tracks only explicitly admitted ordinary draws. Unknown commands or draws
// invalidate the entire candidate, so ending an uncertain pass uses its original
// full render area. A pass containing no draws also retains the full area.
class DrawRenderArea {
 public:
  void Begin(VkExtent2D extent, VkExtent2D granularity) {
    extent_ = extent;
    granularity_ = granularity;
    bounds_.emplace(extent);
  }

  void Disable() { bounds_.reset(); }
  bool Active() const { return bounds_.has_value(); }

  void Include(const VkRect2D* scissor) {
    if (!bounds_) return;
    if (!scissor || scissor->offset.x < 0 || scissor->offset.y < 0 ||
        !scissor->extent.width || !scissor->extent.height) {
      Disable();
      return;
    }
    // The framebuffer already clips fragments outside its physical extent.
    const auto x = uint32_t(scissor->offset.x);
    const auto y = uint32_t(scissor->offset.y);
    const auto right = std::min(uint64_t(extent_.width), uint64_t(x) + scissor->extent.width);
    const auto bottom = std::min(uint64_t(extent_.height), uint64_t(y) + scissor->extent.height);
    if (right <= x || bottom <= y) {
      Disable();
      return;
    }
    bounds_->Include({scissor->offset, {uint32_t(right - x), uint32_t(bottom - y)}});
  }

  std::optional<VkRect2D> Get() const {
    if (!bounds_) return std::nullopt;
    return bounds_->Get(granularity_);
  }

 private:
  std::optional<TransferRenderArea> bounds_;
  VkExtent2D extent_{};
  VkExtent2D granularity_{};
};

}  // namespace rex::gpu::vulkan
