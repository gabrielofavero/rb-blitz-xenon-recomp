// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstddef>
#include <cstdint>
#include <rex/utility.h>
#include "gpu/xenos/host/vulkan/api.h"

namespace rex::gpu::vulkan {
class VulkanDevice;
namespace objects {
// Owns only the host pages. Destroy the Vulkan buffer and free its imported
// VkDeviceMemory before Reset or destruction, including on initialization failure.
class HostMemoryBacking : public rex::NonCopyable {
 public:
  ~HostMemoryBacking();
  bool CreateBuffer(const VulkanDevice* device, VkDeviceSize size, VkBufferUsageFlags usage,
                    VkBuffer& buffer_out, VkDeviceMemory& memory_out, std::uint32_t* type_out = nullptr,
                    VkDeviceSize allocation_limit = VK_WHOLE_SIZE);
  size_t allocation_size() const { return mapping_size_; }
  void Reset();
 private:
  void* mapping_ = nullptr;
  size_t mapping_size_ = 0;
};
}  // namespace objects
}  // namespace rex::gpu::vulkan
