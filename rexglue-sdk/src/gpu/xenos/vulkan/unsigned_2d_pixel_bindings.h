// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>

namespace rex::gpu::vulkan::detail {

inline constexpr uint64_t kAndroidMixedCube2DPixelShader = UINT64_C(0x2D791500C49C6218);
inline constexpr uint32_t kAndroidMixedCube2DOrdinarySlots = UINT32_C(1) << 0;
inline constexpr uint32_t kAndroidMixedCube2DCubeSlots = UINT32_C(1) << 4;

// Require full metadata and current view coverage, with no slot interpreted
// as two dimensions. The audited mixed shader samples only 2D slot 0 and cube
// slot 4; the shader variant changes only ordinary 2D fetches.
constexpr bool IsUnsigned2DPixelBindingLayoutEligible(uint64_t shader_hash, uint32_t used_slots,
                                                       uint32_t ordinary_slots, uint32_t cube_slots,
                                                       uint32_t valid_ordinary_slots,
                                                       uint32_t valid_cube_slots) {
  if (!ordinary_slots || (ordinary_slots & cube_slots) ||
      (ordinary_slots | cube_slots) != used_slots || valid_ordinary_slots != ordinary_slots ||
      valid_cube_slots != cube_slots) {
    return false;
  }
  if (shader_hash == kAndroidMixedCube2DPixelShader) {
    return ordinary_slots == kAndroidMixedCube2DOrdinarySlots &&
           cube_slots == kAndroidMixedCube2DCubeSlots;
  }
  return cube_slots == 0;
}

}  // namespace rex::gpu::vulkan::detail
