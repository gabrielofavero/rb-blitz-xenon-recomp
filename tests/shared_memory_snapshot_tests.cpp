// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "gpu/xenos/shared_memory_snapshot_cache.h"
#include "gpu/xenos/shared_memory_write_watch_bounds.h"
#include "gpu/xenos/vulkan/native_multimesh.h"
#include "gpu/xenos/vulkan/sampled_indexed_vertex.h"
#include "gpu/xenos/pipeline/shader/native_multimesh_vertex_layout.h"
#include <limits>
#include <array>
#include <cstring>
#include <random>
#include <vector>

int main() {
  using namespace rb_blitz::test;
  using rex::gpu::ExpandCpuWriteWatchBounds;
  using rex::gpu::SharedMemorySnapshotCache;

  BeginCase("fine CPU write watches retain neighboring protected resources");
  const auto [fine_first, fine_last] = ExpandCpuWriteWatchBounds(18, 18, 0, 0, 8);
  CHECK_EQ(fine_first, 16u);
  CHECK_EQ(fine_last, 23u);
  const auto [coarse_first, coarse_last] = ExpandCpuWriteWatchBounds(18, 18, 0, 0, 64);
  CHECK_EQ(coarse_first, 0u);
  CHECK_EQ(coarse_last, 63u);

  BeginCase("write watch group bounds exclude untouched GPU-owned pages");
  const auto [gpu_first, gpu_last] = ExpandCpuWriteWatchBounds(
      18, 18, uint64_t(1) << 17, uint64_t(1) << 22, 8);
  CHECK_EQ(gpu_first, 18u);
  CHECK_EQ(gpu_last, 21u);

  BeginCase("watch bounds match a page-wise reference across flag blocks");
  std::mt19937_64 watch_random(0x88776655);
  for (uint32_t group_pages : {8u, 64u}) {
    for (uint32_t first = 0; first < 128; ++first) {
      for (uint32_t last = first; last < 128; ++last) {
        const uint64_t first_gpu = watch_random();
        const uint64_t last_gpu = first / 64 == last / 64 ? first_gpu : watch_random();
        uint32_t expected_first = first;
        uint32_t expected_last = last;
        const uint32_t group_first = first - first % group_pages;
        const uint32_t group_last = last - last % group_pages + group_pages - 1;
        while (expected_first > group_first &&
               !(first_gpu & (uint64_t(1) << ((expected_first - 1) % 64)))) {
          --expected_first;
        }
        while (expected_last < group_last &&
               !(last_gpu & (uint64_t(1) << ((expected_last + 1) % 64)))) {
          ++expected_last;
        }
        const auto [actual_first, actual_last] = ExpandCpuWriteWatchBounds(
            first, last, first_gpu, last_gpu, group_pages);
        CHECK_EQ(actual_first, expected_first);
        CHECK_EQ(actual_last, expected_last);
      }
    }
  }

  constexpr uint32_t page_size = 16;
  using Page = std::array<uint8_t, page_size>;
  Page original{}, changed{}; changed[page_size-1] = 7;
  SharedMemorySnapshotCache cache(8 * page_size, page_size, 2 * page_size);
  BeginCase("exact comparison includes the final byte and owns the uploaded version");
  CHECK_FALSE(cache.Matches(0, original.data()));
  auto* snapshot = cache.RememberUpload(0, original.data());
  CHECK_TRUE(snapshot != original.data());
  CHECK_TRUE(cache.Matches(0, original.data()));
  CHECK_FALSE(cache.Matches(0, changed.data()));
  original[0] = 9;
  CHECK_FALSE(cache.Matches(0, original.data()));
  CHECK_EQ(snapshot[0], 0);
  CHECK_EQ(cache.capacity_bytes(), 2u * page_size);

  BeginCase("GPU writes invalidate intersected pages including shared boundaries");
  cache.RememberUpload(0, original.data());cache.RememberUpload(1, changed.data());
  cache.Invalidate(page_size - 1, page_size);
  CHECK_FALSE(cache.Matches(0, original.data()));
  CHECK_FALSE(cache.Matches(1, changed.data()));
  cache.RememberUpload(0, original.data());cache.RememberUpload(1, changed.data());
  cache.Invalidate(2 * page_size, UINT32_MAX);
  CHECK_TRUE(cache.Matches(0, original.data()));
  CHECK_TRUE(cache.Matches(1, changed.data()));
  cache.Clear();
  CHECK_FALSE(cache.Matches(0, original.data()));
  CHECK_FALSE(cache.Matches(1, changed.data()));

  BeginCase("bounded replacement never returns another page's stale data");
  cache.RememberUpload(0, original.data());cache.RememberUpload(1, changed.data());
  cache.RememberUpload(2, original.data());
  CHECK_FALSE(cache.Matches(0, original.data()));
  CHECK_TRUE(cache.Matches(2, original.data()));
  SharedMemorySnapshotCache disabled(8 * page_size, page_size, 0);
  disabled.RememberUpload(0, original.data());
  CHECK_FALSE(disabled.Matches(0, original.data()));
  CHECK_EQ(disabled.capacity_bytes(), 0u);
  CHECK_FALSE(cache.Matches(8, original.data()));

  BeginCase("copy elision preserves an independent GPU mirror across mixed writers");
  std::array<Page, 8> cpu{}, gpu{};
  std::array<bool, 8> known{};
  SharedMemorySnapshotCache model(8 * page_size, page_size, 3 * page_size);
  std::mt19937 random(0x5841122D);
  struct Event { unsigned page; Page data; bool draw; };
  std::vector<Event> pending;
  auto replay = [&] {
    for (const auto& event : pending) {
      if (event.draw) CHECK_TRUE(gpu[event.page] == event.data);
      else gpu[event.page] = event.data;
    }
    pending.clear();
  };
  unsigned reused = 0, copied = 0;
  for (unsigned n = 0; n < 4000; ++n) {
    const unsigned page = random() % cpu.size();
    if (n % 9 == 0) {
      // A GPU write makes an old CPU upload snapshot unsuitable for reuse,
      // even when the CPU bytes equal that old snapshot.
      Page gpu_write; gpu_write.fill(uint8_t(n));
      pending.push_back({page, gpu_write, false});
      model.Invalidate(page * page_size, (page + 1) * page_size - 1);
      known[page] = true;
    }
    if (n % 4 == 0) cpu[page][random() % page_size] = uint8_t(random());
    if (n % 41 == 0) model.Clear();
    const bool matches = model.Matches(page, cpu[page].data());
    if (matches) {
      CHECK_TRUE(known[page]);
      ++reused;
    } else {
      const auto* data = model.RememberUpload(page, cpu[page].data());
      Page staged;
      std::memcpy(staged.data(), data, page_size);
      pending.push_back({page, staged, false});
      known[page] = true;
      ++copied;
    }
    pending.push_back({page, cpu[page], true});
    if (n % 100 == 99) replay();
  }
  replay();
  CHECK_TRUE(reused > 500);
  CHECK_TRUE(copied > 500);
  using rex::gpu::vulkan::GetNativeMultimeshConstants;
  using rex::gpu::vulkan::NativeMultimeshMeshSize;
  using rex::gpu::vulkan::DecodeNativeMultimeshIndices;
  using rex::gpu::vulkan::SampledMultimesh;
  BeginCase("whole native multimesh intervals keep quotient and matrix selection exact");
  for (uint32_t mesh = 3; mesh <= 65535; mesh += 3) {
    const uint32_t instances = 65535 / mesh;
    const uint32_t total = mesh * instances;
    CHECK_EQ(NativeMultimeshMeshSize(float(mesh), 0.5f, 3.0f, total), mesh);
    CHECK_TRUE(double(instances) * 5.0 / (1u << 23) < 0.5 / mesh);
    // The final ordinal has the largest absolute reciprocal/multiply error,
    // and the first ordinal of this instance is the other boundary.
    for (uint32_t ordinal : {total - mesh, total - 1}) {
      const float q = std::trunc((float(ordinal) + 0.5f) * (1.0f / float(mesh)));
      CHECK_EQ(uint32_t(q), instances - 1);
      CHECK_EQ(uint32_t(float(ordinal) - float(mesh) * q), ordinal % mesh);
    }
  }
  CHECK_EQ(NativeMultimeshMeshSize(9, 0.5f, 3, 19), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(8, 0.5f, 3, 16), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(9, 0, 3, 18), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(9, 0.5f, 4, 18), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(9.5f, 0.5f, 3, 18), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(9, 0.5f, 3, 65538), 0u);
  CHECK_EQ(NativeMultimeshMeshSize(std::numeric_limits<float>::quiet_NaN(), 0.5f, 3, 18), 0u);

  BeginCase("native multimesh uses the exact shader-specific constant sources");
  for (uint64_t hash : SampledMultimesh::kShaderHashes) {
    const auto constants = GetNativeMultimeshConstants(hash);
    CHECK_TRUE(constants.bias_dword != 0 && constants.matrix_stride_dword != 0);
    const uint32_t expected_bias = hash == UINT64_C(0x267714C3FCF0585F) ? 4 * 255 + 1 :
        hash == UINT64_C(0x9A3CDAF12DE7FCF3) ? 4 * 255 + 3 : 4 * 254 + 1;
    const uint32_t expected_matrix = hash == UINT64_C(0x9A3CDAF12DE7FCF3) ? 4 * 253 : 4 * 254 + 2;
    CHECK_EQ(constants.bias_dword, expected_bias);
    CHECK_EQ(constants.matrix_stride_dword, expected_matrix);
    // Make every unused float constant unsuitable for native admission.
    std::array<float, 4 * 256> guest_constants{};
    guest_constants[4 * 86] = 9.0f;
    guest_constants[constants.bias_dword] = 0.5f;
    guest_constants[constants.matrix_stride_dword] = 3.0f;
    CHECK_EQ(NativeMultimeshMeshSize(guest_constants[4 * 86],
        guest_constants[constants.bias_dword], guest_constants[constants.matrix_stride_dword], 18), 9u);
    guest_constants[constants.bias_dword] = 0.0f;
    CHECK_EQ(NativeMultimeshMeshSize(guest_constants[4 * 86],
        guest_constants[constants.bias_dword], guest_constants[constants.matrix_stride_dword], 18), 0u);
  }
  CHECK_EQ(GetNativeMultimeshConstants(UINT64_C(0x7AFECC632A1B894A)).bias_dword, 0u);
  CHECK_EQ(GetNativeMultimeshConstants(UINT64_C(0x7AFECC632A1B894A)).matrix_stride_dword, 0u);

  BeginCase("native multimesh packed vertex input covers only audited dword spans");
  using namespace rex::gpu;
  CHECK_EQ(kNativeMultimeshVertexStride, 36u);
  CHECK_EQ(kNativeMultimeshVertexBinding, 0u);
  CHECK_EQ(kNativeMultimeshVertexFirstLocation, 0u);
  CHECK_EQ(kNativeMultimeshVertexSecondLocation, 1u);
  CHECK_EQ(kNativeMultimeshVertexSecondDword, 4u);
  for (uint64_t hash : SampledMultimesh::kShaderHashes) {
    const auto layout = GetNativeMultimeshVertexLayout(hash);
    CHECK_TRUE(bool(layout));
    CHECK_EQ(layout.first_components, hash == UINT64_C(0x74BF595C29D1427C) ? 4u : 3u);
    CHECK_EQ(layout.second_components, hash == UINT64_C(0x267714C3FCF0585F) ? 1u :
        hash == UINT64_C(0xC91929BEDCBB1B50) ? 3u : 2u);
    CHECK_TRUE(layout.first_components <= kNativeMultimeshVertexSecondDword);
    CHECK_TRUE((kNativeMultimeshVertexSecondDword + layout.second_components) * sizeof(uint32_t) <=
               kNativeMultimeshVertexStride);
    // The native full-stream bound admits no access beyond dword 6.
    CHECK_TRUE(kNativeMultimeshVertexSecondDword + layout.second_components <= 7u);
  }
  CHECK_FALSE(bool(GetNativeMultimeshVertexLayout(UINT64_C(0x7AFECC632A1B894A))));

  BeginCase("native multimesh full stream preserves endian order, duplicates, and bounds");
  const std::array<uint32_t, 6> decoded = {2, 0, 1, 2, 1, 3};
  for (uint32_t endian = 0; endian < 4; ++endian) {
    auto raw = decoded;
    for (auto& index : raw) index = SampledMultimesh::DecodeWord(index, endian);
    CHECK_TRUE(DecodeNativeMultimeshIndices(raw, endian, 34));
    CHECK_TRUE(raw == decoded);
  }
  auto invalid = decoded;
  CHECK_FALSE(DecodeNativeMultimeshIndices(invalid, 0, 33));
  invalid.back() = 65536;
  CHECK_FALSE(DecodeNativeMultimeshIndices(invalid, 0, UINT32_MAX));
  CHECK_FALSE(DecodeNativeMultimeshIndices(invalid, 4, UINT32_MAX));
  CHECK_FALSE(DecodeNativeMultimeshIndices({}, 0, 34));
  SampledMultimesh diagnostics;
  diagnostics.Begin();
  diagnostics.Select(SampledMultimesh::kShaderHashes.front(), 18, true, true, 6);
  diagnostics.Select(SampledMultimesh::kShaderHashes.front(), 12, true, false, 6);
  diagnostics.Select(SampledMultimesh::kShaderHashes.front(), 6);
  const auto& native_workload = diagnostics.GetWorkload(0);
  CHECK_EQ(native_workload.host_elements, 36u);
  CHECK_EQ(native_workload.native_eligible_draws, 2u);
  CHECK_EQ(native_workload.native_used_draws, 1u);
  CHECK_EQ(native_workload.native_used_host_elements, 18u);
  CHECK_EQ(native_workload.native_mesh_indices, 6u);
  for (size_t index = 1; index < SampledMultimesh::kShaderHashes.size(); ++index) {
    diagnostics.Select(SampledMultimesh::kShaderHashes[index], 9, true, true, 3);
    CHECK_EQ(diagnostics.GetWorkload(index).native_mesh_indices, 3u);
    CHECK_EQ(diagnostics.GetWorkload(index).native_used_draws, 1u);
  }
  BeginCase("nested native vertex input receipts distinguish readiness and fallback");
  diagnostics.Begin();
  auto hash = SampledMultimesh::kShaderHashes.front();
  diagnostics.Select(hash, 18, true, true, 6, true, true);
  diagnostics.Select(hash, 12, true, true, 6, true, false);
  diagnostics.Select(hash, 9, true, false, 3, true, false);
  diagnostics.Select(hash, 6, false, false, 0, false, false);
  const auto& vertex_input_workload = diagnostics.GetWorkload(0);
  CHECK_EQ(vertex_input_workload.native_eligible_draws, 3u);
  CHECK_EQ(vertex_input_workload.native_used_draws, 2u);
  CHECK_EQ(vertex_input_workload.native_vertex_input_eligible_draws, 3u);
  CHECK_EQ(vertex_input_workload.native_vertex_input_used_draws, 1u);
  CHECK_EQ(vertex_input_workload.native_vertex_input_used_host_elements, 18u);

  BeginCase("sampled indexed vertex receipts use bounded complete index spans");
  using rex::gpu::vulkan::SampledIndexedVertex;
  const auto& indexed_layouts = SampledIndexedVertex::kLayouts;
  CHECK_EQ(indexed_layouts[0].dword_mask, 0x17u);
  CHECK_EQ(indexed_layouts[1].dword_mask, 0x1B7u);
  CHECK_EQ(indexed_layouts[1].last_dword, 8u);
  CHECK_EQ(indexed_layouts[2].last_dword, 5u);
  CHECK_EQ(indexed_layouts[3].last_dword, 5u);
  CHECK_EQ(indexed_layouts[4].last_dword, 4u);
  SampledIndexedVertex indexed_diagnostics;
  indexed_diagnostics.Begin();
  CHECK_EQ(indexed_diagnostics.Select(0, 18), 1u);
  CHECK_EQ(indexed_diagnostics.Select(0, 6), 2u);
  CHECK_EQ(indexed_diagnostics.Select(0, 12), 0u);
  CHECK_EQ(indexed_diagnostics.GetWorkload(0).host_elements, 36u);
  CHECK_EQ(indexed_diagnostics.GetWorkload(0).receipt_elements, 24u);
  CHECK_EQ(indexed_diagnostics.GetWorkload(0).receipts, 2u);
  CHECK_EQ(indexed_diagnostics.Select(1, 3), 1u);
  indexed_diagnostics.Begin();
  CHECK_EQ(indexed_diagnostics.GetWorkload(0).draws, 0u);

  const auto& indexed_layout = indexed_layouts[0];
  const std::array<uint8_t, 6> raw16 = {0, 0, 1, 0, 3, 0};
  auto indexed_stats = SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 0, 0, 0x00FFFFFF, UINT32_MAX, 32, indexed_layout);
  CHECK_EQ(indexed_stats.indices, 3u);
  CHECK_EQ(indexed_stats.effective_max, 3u);
  CHECK_EQ(indexed_stats.changed_indices, 0u);
  CHECK_TRUE(indexed_stats.raw_identity);
  CHECK_TRUE(indexed_stats.fits_uint16);
  CHECK_TRUE(indexed_stats.vertex_bounds);
  CHECK_FALSE(SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 0, 0, 0x00FFFFFF, UINT32_MAX, 31, indexed_layout).vertex_bounds);
  CHECK_FALSE(SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 0, 0, 0x00FFFFFF, UINT32_MAX, 32, indexed_layouts[1]).vertex_bounds);
  CHECK_TRUE(SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 0, 0, 0x00FFFFFF, UINT32_MAX, 36, indexed_layouts[1]).vertex_bounds);

  BeginCase("sampled indexed vertex remap preserves endian, wrapping offset and clamp");
  const std::array<uint8_t, 6> swapped16 = {0, 0, 0, 2, 0, 5};
  indexed_stats = SampledIndexedVertex::AnalyzeIndices(
      swapped16, 2, 1, UINT32_MAX, 0, 3, UINT32_MAX, 32, indexed_layout);
  CHECK_EQ(indexed_stats.raw_min, 0u);
  CHECK_EQ(indexed_stats.raw_max, 0x500u);
  CHECK_EQ(indexed_stats.effective_min, 1u);
  CHECK_EQ(indexed_stats.effective_max, 3u);
  CHECK_EQ(indexed_stats.changed_indices, 3u);
  CHECK_FALSE(indexed_stats.raw_identity);
  CHECK_TRUE(indexed_stats.fits_uint16);
  CHECK_TRUE(indexed_stats.vertex_bounds);
  for (uint32_t endian = 0; endian < 4; ++endian) {
    const uint32_t raw = SampledMultimesh::DecodeWord(0xFF000003, endian);
    const std::array<uint8_t, 8> raw32 = {
        uint8_t(raw), uint8_t(raw >> 8), uint8_t(raw >> 16), uint8_t(raw >> 24),
        0xFF, 0xFF, 0xFF, 0xFF};
    indexed_stats = SampledIndexedVertex::AnalyzeIndices(
        raw32, 4, endian, 1, 0, 0x00FFFFFF, UINT32_MAX, 41, indexed_layout);
    CHECK_EQ(indexed_stats.effective_min, 1u);
    CHECK_EQ(indexed_stats.effective_max, 4u);
    CHECK_EQ(indexed_stats.changed_indices, 2u);
    CHECK_TRUE(indexed_stats.vertex_bounds);
  }
  indexed_stats = SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 65536, 0, 0x00FFFFFF, UINT32_MAX, 600000, indexed_layout);
  CHECK_FALSE(indexed_stats.fits_uint16);
  CHECK_TRUE(indexed_stats.vertex_bounds);
  CHECK_EQ(SampledIndexedVertex::AnalyzeIndices(
      std::span(raw16).first(5), 2, 0, 0, 0, 3, UINT32_MAX, 32, indexed_layout).indices, 0u);
  CHECK_EQ(SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 2, 0, 0, 3, UINT32_MAX, 32, indexed_layout).indices, 0u);
  CHECK_EQ(SampledIndexedVertex::AnalyzeIndices(
      raw16, 2, 0, 0, 3, 0, UINT32_MAX, 32, indexed_layout).indices, 0u);
  return Finish();
}
