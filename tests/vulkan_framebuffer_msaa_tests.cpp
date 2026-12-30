// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "gpu/xenos/vulkan/framebuffer_msaa.h"

using namespace rb_blitz::test;
using rex::gpu::vulkan::ShouldUse4xBackingForIntegerTransfers;

int main() {
  constexpr auto all_samples = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
  constexpr auto emulated_samples = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;

  BeginCase("2x integer sampling retains native attachment backing");
  CHECK_FALSE(ShouldUse4xBackingForIntegerTransfers(all_samples, all_samples));

  BeginCase("missing 2x integer sampling can use compatible 4x attachment backing");
  CHECK_TRUE(ShouldUse4xBackingForIntegerTransfers(all_samples, emulated_samples));

  BeginCase("4x fallback requires renderable and sampleable attachment and integer views");
  CHECK_FALSE(ShouldUse4xBackingForIntegerTransfers(all_samples, VK_SAMPLE_COUNT_1_BIT));
  CHECK_FALSE(ShouldUse4xBackingForIntegerTransfers(VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT,
                                                    emulated_samples));

  return Finish();
}
