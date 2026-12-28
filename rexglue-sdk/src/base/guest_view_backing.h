// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <iterator>
#include <rex/memory/virtual_memory.h>

namespace rex::memory::detail {

// Sharing is needed only where another view overlaps these backing bytes.
// Compare inclusive intervals so adjacent private ranges stay independent.
template <typename Views>
constexpr bool GuestViewHasBackingAlias(const Views& views, size_t index) {
  const auto& view = views[index];
  const u64 begin = view.target_address;
  const u64 end = begin + (view.virtual_address_end - view.virtual_address_start);
  for (size_t other = 0; other < std::size(views); ++other) {
    if (other == index) continue;
    const auto& candidate = views[other];
    const u64 other_begin = candidate.target_address;
    const u64 other_end = other_begin +
                         (candidate.virtual_address_end - candidate.virtual_address_start);
    if (begin <= other_end && other_begin <= end) return true;
  }
  return false;
}

inline void* ReserveGuestView(FileMappingHandle mapping, void* address, size_t length,
                              size_t offset, bool shared) {
  if (shared) return MapFileView(mapping, address, length, PageAccess::kReadWrite, offset);
  void* reserved = AllocFixed(address, length, AllocationType::kReserve, PageAccess::kReadWrite);
  if (reserved && reserved != address) {
    DeallocFixed(reserved, length, DeallocationType::kRelease);
    return nullptr;
  }
  return reserved;
}

inline bool ReleaseGuestView(FileMappingHandle mapping, void* address, size_t length, bool shared) {
  return shared ? UnmapFileView(mapping, address, length)
                : DeallocFixed(address, length, DeallocationType::kRelease);
}

}  // namespace rex::memory::detail
