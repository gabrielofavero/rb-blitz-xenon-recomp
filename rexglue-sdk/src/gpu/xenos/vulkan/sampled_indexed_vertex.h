// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "gpu/xenos/vulkan/sampled_multimesh.h"

namespace rex::gpu::vulkan {

// Archived ordinary indexed vertex shaders using only slot 95, with a 9-dword
// record stride and the following raw dword offsets.
class SampledIndexedVertex {
 public:
  struct Layout {
    uint64_t shader_hash;
    uint32_t dword_mask;
    uint32_t last_dword;
  };
  static constexpr std::array<Layout, 5> kLayouts = {{
      {UINT64_C(0x7AFECC632A1B894A), 0x017, 4},
      {UINT64_C(0x8043256BDCB59A6E), 0x1B7, 8},
      {UINT64_C(0x8C7549F6CFC56589), 0x037, 5},
      {UINT64_C(0xE7E53E3202877C70), 0x037, 5},
      {UINT64_C(0x15AA57AB1A78EE22), 0x017, 4},
  }};
  static constexpr uint32_t kStrideWords = 9;
  static constexpr uint32_t kReceiptsPerShader = 2;
  static constexpr uint32_t kVertexIndexMask = 0x00FFFFFF;

  struct Workload {
    uint32_t draws = 0;
    uint64_t host_elements = 0;
    uint32_t receipts = 0;
    uint64_t receipt_elements = 0;
  };

  void Begin() { workloads_ = {}; }

  // All matching draws contribute workload totals, but only two produce a
  // detailed receipt and may copy the retained index bytes.
  uint32_t Select(size_t layout_index, uint32_t host_elements) {
    auto& workload = workloads_[layout_index];
    ++workload.draws;
    workload.host_elements += host_elements;
    if (workload.receipts == kReceiptsPerShader) return 0;
    ++workload.receipts;
    workload.receipt_elements += host_elements;
    return workload.draws;
  }

  const Workload& GetWorkload(size_t index) const { return workloads_[index]; }

  struct IndexStats {
    uint32_t indices = 0;
    uint32_t raw_min = 0;
    uint32_t raw_max = 0;
    uint32_t effective_min = 0;
    uint32_t effective_max = 0;
    uint32_t changed_indices = 0;
    bool raw_identity = false;
    bool fits_uint16 = false;
    bool vertex_bounds = false;
  };

  // Match the ordinary vertex shader's initial vertex-index remap: closing
  // index substitution, endian conversion, wrapping add, 24-bit mask, clamp.
  // The compared value is exactly representable as a float whenever an
  // in-bounds packed record in 512 MiB of shared memory has been proven.
  static IndexStats AnalyzeIndices(std::span<const uint8_t> bytes, uint32_t index_bytes,
                                   uint32_t endian, uint32_t offset, uint32_t minimum,
                                   uint32_t maximum, uint32_t closing_index,
                                   uint32_t fetch_words, const Layout& layout) {
    if (bytes.empty() || (index_bytes != 2 && index_bytes != 4) ||
        bytes.size() % index_bytes || endian > 3 || minimum > maximum ||
        (index_bytes == 2 && endian > 1)) {
      return {};
    }
    IndexStats stats;
    stats.raw_min = UINT32_MAX;
    stats.effective_min = UINT32_MAX;
    stats.indices = uint32_t(bytes.size() / index_bytes);
    for (size_t pos = 0; pos < bytes.size(); pos += index_bytes) {
      uint32_t raw = uint32_t(bytes[pos]) | (uint32_t(bytes[pos + 1]) << 8);
      if (index_bytes == 4) {
        raw |= (uint32_t(bytes[pos + 2]) << 16) | (uint32_t(bytes[pos + 3]) << 24);
      }
      const uint32_t decoded = SampledMultimesh::DecodeWord(
          raw == closing_index ? 0 : raw, endian);
      const uint32_t effective = std::clamp((decoded + offset) & kVertexIndexMask,
                                            minimum, maximum);
      stats.raw_min = std::min(stats.raw_min, raw);
      stats.raw_max = std::max(stats.raw_max, raw);
      stats.effective_min = std::min(stats.effective_min, effective);
      stats.effective_max = std::max(stats.effective_max, effective);
      stats.changed_indices += raw != effective;
    }
    stats.raw_identity = stats.changed_indices == 0;
    stats.fits_uint16 = stats.effective_max <= UINT16_MAX;
    stats.vertex_bounds = stats.effective_max <= kVertexIndexMask &&
        uint64_t(stats.effective_max) * kStrideWords + layout.last_dword < fetch_words;
    return stats;
  }

 private:
  std::array<Workload, kLayouts.size()> workloads_{};
};

}  // namespace rex::gpu::vulkan
