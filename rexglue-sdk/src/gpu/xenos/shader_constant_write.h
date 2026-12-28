// Copyright (c) 2026 ReXGlue contributors.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cmath>
#include <cstddef>

#include <rex/memory/endian.h>
#include <rex/platform.h>
#include <rex/types.h>
#if (REX_PLATFORM_MAC || REX_PLATFORM_IOS) && REX_ARCH_ARM64
#include <arm_neon.h>
#else
#include <simde/x86/ssse3.h>
#endif

namespace rex::gpu {

// Compare bitwise to the big endian packet words. Equal float values may have
// different guest bits (for example, NaN payloads and signed zero).
inline bool ShaderConstantRangeUnchanged(const u32* registers, const u32* packet, size_t count) {
  size_t i = 0;
#if (REX_PLATFORM_MAC || REX_PLATFORM_IOS) && REX_ARCH_ARM64
  for (; count - i >= 4; i += 4) {
    const auto next = vreinterpretq_u32_u8(
        vrev32q_u8(vld1q_u8(reinterpret_cast<const u8*>(packet + i))));
    const auto current = vld1q_u32(registers + i);
    // Reduce the differing bits directly instead of packing comparison lanes.
    if (vmaxvq_u32(veorq_u32(next, current)) != 0) {
      return false;
    }
  }
#else
  const auto swap_dwords = simde_mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4,
                                              11, 10, 9, 8, 15, 14, 13, 12);
  for (; count - i >= 4; i += 4) {
    const auto next = simde_mm_shuffle_epi8(
        simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(packet + i)), swap_dwords);
    const auto current =
        simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(registers + i));
    if (simde_mm_movemask_epi8(simde_mm_cmpeq_epi32(next, current)) != 0xFFFF) {
      return false;
    }
  }
#endif
  for (; i < count; ++i) {
    if (registers[i] != memory::load_and_swap<u32>(packet + i)) {
      return false;
    }
  }
  return true;
}

}  // namespace rex::gpu
