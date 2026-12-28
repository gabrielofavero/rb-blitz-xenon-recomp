// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rex::gpu::vulkan {

// Exact archived shaders with slot-94 uint32 index indirection followed by a
// slot-95 packed vertex fetch and a software-computed instance matrix index.
class SampledMultimesh {
 public:
  static constexpr std::array<uint64_t, 6> kShaderHashes = {
      UINT64_C(0xC526432A87EAEEF6), UINT64_C(0x749E64DDEF5AB99F),
      UINT64_C(0xC91929BEDCBB1B50), UINT64_C(0x74BF595C29D1427C),
      UINT64_C(0x267714C3FCF0585F), UINT64_C(0x9A3CDAF12DE7FCF3)};
  static constexpr uint32_t kPrefixWords = 512;
  static constexpr uint32_t kReceiptsPerShader = 4;

  struct Workload {
    uint32_t draws = 0;
    uint64_t host_elements = 0;
    uint32_t receipts = 0;
    uint32_t native_eligible_draws = 0;
    uint32_t native_used_draws = 0;
    uint64_t native_used_host_elements = 0;
    uint64_t native_mesh_indices = 0;
    uint32_t native_vertex_input_eligible_draws = 0;
    uint32_t native_vertex_input_used_draws = 0;
    uint64_t native_vertex_input_used_host_elements = 0;
  };

  void Begin() {
    workloads_ = {};
    // Always retain a first draw, and rotate the remaining receipt window
    // across the next 48 invocations of each shader over successive samples.
    window_first_ = 2 + (sample_++ % 16) * (kReceiptsPerShader - 1);
  }

  // Zero means no detailed receipt. A positive value is the shader-specific
  // draw ordinal, not the ordinal of the selected draw pass.
  uint32_t Select(uint64_t shader_hash, uint32_t host_elements, bool native_eligible = false,
                  bool native_used = false, uint32_t native_mesh_size = 0,
                  bool vertex_input_eligible = false, bool vertex_input_used = false) {
    const auto found = std::ranges::find(kShaderHashes, shader_hash);
    if (found == kShaderHashes.end()) return 0;
    auto& workload = workloads_[size_t(found - kShaderHashes.begin())];
    const uint32_t ordinal = ++workload.draws;
    workload.host_elements += host_elements;
    workload.native_eligible_draws += native_eligible;
    if (native_used) {
      ++workload.native_used_draws;
      workload.native_used_host_elements += host_elements;
      workload.native_mesh_indices += native_mesh_size;
    }
    workload.native_vertex_input_eligible_draws += vertex_input_eligible;
    if (vertex_input_used) {
      ++workload.native_vertex_input_used_draws;
      workload.native_vertex_input_used_host_elements += host_elements;
    }
    if (ordinal == 1 ||
        (ordinal >= window_first_ && ordinal < window_first_ + kReceiptsPerShader - 1)) {
      ++workload.receipts;
      return ordinal;
    }
    return 0;
  }

  const Workload& GetWorkload(size_t shader_index) const { return workloads_[shader_index]; }

  struct PrefixStats {
    uint32_t words = 0;
    uint32_t distinct = 0;
    uint32_t minimum = 0;
    uint32_t maximum = 0;
    uint32_t lru16_hits = 0;
    uint32_t lru32_hits = 0;
  };

  // Xenos vertex fetch endian modes on a little-endian Android host.
  static uint32_t DecodeWord(uint32_t raw, uint32_t endian) {
    switch (endian) {
      case 1:
        return ((raw & UINT32_C(0x00FF00FF)) << 8) | ((raw & UINT32_C(0xFF00FF00)) >> 8);
      case 2: return std::byteswap(raw);
      case 3: return std::rotl(raw, 16);
      default: return raw;
    }
  }

  // A model of index reuse in the captured prefix, not a measured Vulkan
  // post-transform cache hit rate or a proof of the consumed index range.
  static PrefixStats AnalyzePrefix(std::span<uint32_t> words, uint32_t endian) {
    if (words.empty() || words.size() > kPrefixWords || endian > 3) return {};
    PrefixStats stats;
    stats.words = uint32_t(words.size());
    Lru<16> lru16;
    Lru<32> lru32;
    for (uint32_t& word : words) {
      word = DecodeWord(word, endian);
      stats.lru16_hits += lru16.Access(word);
      stats.lru32_hits += lru32.Access(word);
    }
    std::ranges::sort(words);
    stats.minimum = words.front();
    stats.maximum = words.back();
    stats.distinct = 1;
    for (size_t index = 1; index < words.size(); ++index) {
      stats.distinct += words[index] != words[index - 1];
    }
    return stats;
  }

 private:
  template <size_t Capacity>
  class Lru {
   public:
    bool Access(uint32_t index) {
      const auto end = entries_.begin() + used_;
      const auto found = std::find(entries_.begin(), end, index);
      const bool hit = found != end;
      const auto move_end = hit ? found + 1 : entries_.begin() + std::min(used_ + 1, Capacity);
      std::move_backward(entries_.begin(), move_end - 1, move_end);
      entries_.front() = index;
      used_ = std::min(used_ + size_t(!hit), Capacity);
      return hit;
    }

   private:
    std::array<uint32_t, Capacity> entries_{};
    size_t used_ = 0;
  };

  std::array<Workload, kShaderHashes.size()> workloads_{};
  uint32_t sample_ = 0;
  uint32_t window_first_ = 2;
};

}  // namespace rex::gpu::vulkan
