// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>

#include <rex/xenos/register.h>

namespace rex::gpu {

// PM4 writes only need to know whether to warn. Keep the metadata lookup for
// callers that need the name or type, and derive both from the same table.
inline bool HasXenosRegisterMetadata(u32 index) {
  static constexpr auto known = [] {
    std::array<u64, (xenos::RegisterFile::kRegisterCount + 63) / 64> result{};
#define REXGPU_REGISTER(index, type, name) result[(index) / 64] |= u64{1} << ((index) % 64);
#include <rex/xenos/register_table.inc>
#undef REXGPU_REGISTER
    return result;
  }();
  return index < xenos::RegisterFile::kRegisterCount &&
         ((known[index / 64] >> (index % 64)) & 1);
}

}  // namespace rex::gpu
