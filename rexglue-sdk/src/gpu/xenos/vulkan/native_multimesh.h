// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <cmath>
#include <cstdint>
#include <span>

#include "gpu/xenos/vulkan/sampled_multimesh.h"

namespace rex::gpu::vulkan {

struct NativeMultimeshConstants {
  uint32_t bias_dword = 0;
  uint32_t matrix_stride_dword = 0;
};

// The initial ALU prefix uses the same c86.x mesh size in all six shaders,
// but two variants source the bias and matrix stride from different constants.
// Keep the original shader arithmetic and validate the actual source registers.
constexpr NativeMultimeshConstants GetNativeMultimeshConstants(uint64_t shader_hash) {
  switch (shader_hash) {
    case UINT64_C(0xC526432A87EAEEF6):
    case UINT64_C(0x749E64DDEF5AB99F):
    case UINT64_C(0xC91929BEDCBB1B50):
    case UINT64_C(0x74BF595C29D1427C):
      return {4 * 254 + 1, 4 * 254 + 2};
    case UINT64_C(0x267714C3FCF0585F):
      return {4 * 255 + 1, 4 * 254 + 2};
    case UINT64_C(0x9A3CDAF12DE7FCF3):
      return {4 * 255 + 3, 4 * 253};
    default:
      return {};
  }
}

// For the audited shaders, the guest computes q = trunc((v + .5) * RCP(N))
// and the slot-94 ordinal v - N*q. With M=N*K <= 65535, v+.5 is exact,
// and the quotient is at least .5/N from either integer boundary. Even
// allowing 2.5 ULP error for Vulkan division and float multiplication,
// the error is below K*5*2^-23 < .5/N. q=floor(v/N); N*q and q*3
// are exact floats. A whole instance may therefore use v=instance*N.
inline uint32_t NativeMultimeshMeshSize(float mesh_elements, float bias, float matrix_stride,
                                        uint32_t elements) {
  if (bias != 0.5f || matrix_stride != 3.0f || !std::isfinite(mesh_elements) ||
      mesh_elements < 3.0f || mesh_elements > 65535.0f ||
      mesh_elements != std::trunc(mesh_elements) || !elements || elements > 65535) return 0;
  const uint32_t mesh = uint32_t(mesh_elements);
  return mesh % 3 == 0 && elements % mesh == 0 ? mesh : 0;
}

// Decode every consumed dword. The audited slot-95 fetches use a nine-word
// stride and offsets through six; use the largest bound for all variants.
// UINT16 limits the host buffer representation, with generic fallback for
// larger values. It also guarantees exact float conversion of every index.
inline bool DecodeNativeMultimeshIndices(std::span<uint32_t> words, uint32_t endian,
                                          uint32_t vertex_fetch_words) {
  if (words.empty() || endian > 3 || vertex_fetch_words < 7) return false;
  const uint32_t max_vertex = (vertex_fetch_words - 7) / 9;
  for (uint32_t& word : words) {
    word = SampledMultimesh::DecodeWord(word, endian);
    if (word > UINT16_MAX || word > max_vertex) return false;
  }
  return true;
}

}  // namespace rex::gpu::vulkan
