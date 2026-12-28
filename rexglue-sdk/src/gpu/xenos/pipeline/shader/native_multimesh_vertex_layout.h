// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cstdint>

namespace rex::gpu {

struct NativeMultimeshVertexLayout {
  uint32_t first_components = 0;
  uint32_t second_components = 0;

  constexpr explicit operator bool() const { return first_components && second_components; }
};

inline constexpr uint32_t kNativeMultimeshVertexBinding = 0;
inline constexpr uint32_t kNativeMultimeshVertexStride = 36;
inline constexpr uint32_t kNativeMultimeshVertexFirstLocation = 0;
inline constexpr uint32_t kNativeMultimeshVertexSecondLocation = 1;
inline constexpr uint32_t kNativeMultimeshVertexSecondDword = 4;

// Raw unsigned dword spans of the audited slot-95 fetches. The first
// attribute starts at dword zero, and the second starts at dword four.
constexpr NativeMultimeshVertexLayout GetNativeMultimeshVertexLayout(uint64_t shader_hash) {
  switch (shader_hash) {
    case UINT64_C(0xC526432A87EAEEF6):
    case UINT64_C(0x749E64DDEF5AB99F):
    case UINT64_C(0x9A3CDAF12DE7FCF3):
      return {3, 2};
    case UINT64_C(0xC91929BEDCBB1B50):
      return {3, 3};
    case UINT64_C(0x267714C3FCF0585F):
      return {3, 1};
    case UINT64_C(0x74BF595C29D1427C):
      return {4, 2};
    default:
      return {};
  }
}

}  // namespace rex::gpu
