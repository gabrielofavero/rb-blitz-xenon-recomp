// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <vulkan/vulkan_core.h>

namespace rex::gpu::vulkan {

// A guest 2x target can stay on the framebuffer path if only its optional
// native 2x integer sampled view is unavailable and every 4x view is supported.
constexpr bool ShouldUse4xBackingForIntegerTransfers(VkSampleCountFlags attachment_samples,
                                                     VkSampleCountFlags integer_samples) {
  return !(integer_samples & VK_SAMPLE_COUNT_2_BIT) &&
         (attachment_samples & integer_samples & VK_SAMPLE_COUNT_4_BIT);
}

}  // namespace rex::gpu::vulkan
