// SPDX-License-Identifier: BSD-3-Clause
#include "gpu/xenos/vulkan/unsigned_2d_pixel_bindings.h"
#include "rex_test.h"

namespace {
using namespace rex::gpu::vulkan::detail;

REX_TEST_CASE("ordinary unsigned 2D pixel admission requires every used slot",
              "[gpu][unsigned_2d_pixel_bindings]") {
  constexpr uint64_t kOtherShader = UINT64_C(0x1F28609B5A7DA353);
  constexpr uint32_t kSlots = (UINT32_C(1) << 0) | (UINT32_C(1) << 2);
  CHECK(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, kSlots, kSlots, 0, kSlots, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, 0, 0, 0, 0, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, kSlots, kSlots, 0, 1, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, kSlots, 1, 0, 1, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, 1, kSlots, 0, kSlots, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kOtherShader, kSlots, kSlots, 0, kSlots, 1));
}

REX_TEST_CASE("mixed unsigned 2D pixel admission is limited to the audited distinct slots",
              "[gpu][unsigned_2d_pixel_bindings]") {
  constexpr auto kShader = kAndroidMixedCube2DPixelShader;
  constexpr uint32_t kOrdinary = kAndroidMixedCube2DOrdinarySlots;
  constexpr uint32_t kCube = kAndroidMixedCube2DCubeSlots;
  constexpr uint32_t kUsed = kOrdinary | kCube;
  CHECK(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kOrdinary, kCube, kOrdinary, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(1, kUsed, kOrdinary, kCube, kOrdinary, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kCube, kOrdinary, kCube, kOrdinary));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kOrdinary, kCube, 0, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kOrdinary, kCube, kOrdinary, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kUsed, kCube, kUsed, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kOrdinary, kOrdinary, 0, kOrdinary, 0));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kCube, 0, kCube, 0, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed | 2, kOrdinary, kCube, kOrdinary, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kOrdinary, kCube, kUsed, kCube));
  CHECK_FALSE(IsUnsigned2DPixelBindingLayoutEligible(kShader, kUsed, kOrdinary, kCube, kOrdinary, kUsed));
}
}  // namespace
