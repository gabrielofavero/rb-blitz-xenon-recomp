// SPDX-License-Identifier: GPL-2.0-only
// Headless native coverage of the Xbox guest view backing and lifetime policy.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <array>
#include <cstdint>
#include "base/guest_view_backing.h"
#include "check.h"

using namespace rb_blitz::test;
using namespace rex::memory;
using namespace rex::memory::detail;

struct View {
  uint64_t virtual_address_start, virtual_address_end, target_address;
  void* address = nullptr;
};

void TestIntervals() {
  BeginCase("adjacent backing intervals stay private; a one-byte overlap requires sharing");
  constexpr View disjoint[]{{0, 0xfff, 0}, {0x1000, 0x1fff, 0x1000}};
  constexpr View overlap[]{{0, 0xfff, 0}, {0x1000, 0x1fff, 0xfff}};
  CHECK_FALSE(GuestViewHasBackingAlias(disjoint, 0));
  CHECK_FALSE(GuestViewHasBackingAlias(disjoint, 1));
  CHECK_TRUE(GuestViewHasBackingAlias(overlap, 0));
  CHECK_TRUE(GuestViewHasBackingAlias(overlap, 1));
}

void TestNativeViews() {
  BeginCase("private virtual heaps preserve exact addresses, while XEX and physical views alias");
  std::array views{
    View{0, 0x3fffffff, 0}, View{0x40000000, 0x7effffff, 0x40000000},
    View{0x7f000000, 0x7fffffff, 0x100000000},
    View{0x80000000, 0x8fffffff, 0x80000000}, View{0x90000000, 0x9fffffff, 0x80000000},
    View{0xa0000000, 0xbfffffff, 0x100000000}, View{0xc0000000, 0xdfffffff, 0x100000000},
    View{0xe0000000, 0xffffffff, 0x100001000}, View{0x100000000, 0x11fffffff, 0x100000000}
  };
  const auto name = CreateFileMappingName("blitz_guest_view_test_");
  const auto section = CreateFileMappingHandle(name, 0x120010000ull, PageAccess::kReadWrite, false);
  CHECK_TRUE(section != kFileMappingHandleInvalid);
  if (section == kFileMappingHandleInvalid) return;
  uintptr_t base = 0;
  for (unsigned shift = 32; shift < 36 && !base; ++shift) {
    const uintptr_t candidate = uintptr_t{1} << shift;
    bool mapped = true;
    for (size_t i = 0; i < views.size(); ++i) {
      auto& view = views[i];
      view.address = ReserveGuestView(section,
          reinterpret_cast<void*>(candidate + view.virtual_address_start),
          view.virtual_address_end - view.virtual_address_start + 1,
          view.target_address, GuestViewHasBackingAlias(views, i));
      if (!view.address) { mapped = false; break; }
    }
    if (mapped) { base = candidate; break; }
    for (size_t i = views.size(); i-- > 0;) {
      if (!views[i].address) continue;
      CHECK_TRUE(ReleaseGuestView(section, views[i].address,
          views[i].virtual_address_end - views[i].virtual_address_start + 1,
          GuestViewHasBackingAlias(views, i)));
      views[i].address = nullptr;
    }
  }
  CHECK_TRUE(base != 0);
  if (!base) { CloseFileMappingHandle(section, name); return; }
  for (size_t i = 0; i < views.size(); ++i) {
    MEMORY_BASIC_INFORMATION region{};
    CHECK_TRUE(VirtualQuery(views[i].address, &region, sizeof(region)) != 0);
    const bool shared = GuestViewHasBackingAlias(views, i);
    CHECK_EQ(region.Type, shared ? MEM_MAPPED : MEM_PRIVATE);
    CHECK_EQ(reinterpret_cast<uintptr_t>(views[i].address), base + views[i].virtual_address_start);
    CHECK_EQ(shared, i >= 2);
  }
  auto* heap = reinterpret_cast<unsigned char*>(base + 0x40800000);
  constexpr size_t bytes = 160038912;
  const bool committed = AllocFixed(heap, bytes, AllocationType::kCommit, PageAccess::kReadWrite) == heap;
  CHECK_TRUE(committed);
  if (committed) {
    heap[0] = 0x12; heap[bytes - 1] = 0x34;
    CHECK_TRUE(Protect(heap, 65536, PageAccess::kReadOnly, nullptr));
    CHECK_TRUE(Protect(heap, 65536, PageAccess::kReadWrite, nullptr));
    CHECK_EQ(heap[0], 0x12);
    CHECK_EQ(heap[bytes - 1], 0x34);
    CHECK_TRUE(DeallocFixed(heap, bytes, DeallocationType::kDecommit));
    CHECK_TRUE(AllocFixed(heap, bytes, AllocationType::kCommit, PageAccess::kReadWrite) == heap);
    CHECK_EQ(heap[0], 0);
    CHECK_EQ(heap[bytes - 1], 0);
  }
  auto* raw = static_cast<unsigned char*>(views[8].address);
  const bool physical = AllocFixed(raw, 0x20000000, AllocationType::kCommit, PageAccess::kReadWrite) == raw;
  CHECK_TRUE(physical);
  if (physical) {
    *reinterpret_cast<uint32_t*>(raw + 4096) = 0x12345678;
    for (size_t i : {2u, 5u, 6u, 7u}) {
      auto* alias = static_cast<unsigned char*>(views[i].address) + (i == 7 ? 0 : 4096);
      CHECK_EQ(*reinterpret_cast<uint32_t*>(alias), 0x12345678);
    }
  }
  auto* image = static_cast<unsigned char*>(views[3].address);
  const bool executable = AllocFixed(image, 65536, AllocationType::kCommit, PageAccess::kReadWrite) == image;
  CHECK_TRUE(executable);
  if (executable) {
    image[42] = 0x56;
    CHECK_EQ(static_cast<unsigned char*>(views[4].address)[42], 0x56);
  }
  BeginCase("every private reservation and shared mapping releases its entire view");
  for (size_t i = views.size(); i-- > 0;) {
    const auto address = views[i].address;
    CHECK_TRUE(ReleaseGuestView(section, address,
        views[i].virtual_address_end - views[i].virtual_address_start + 1,
        GuestViewHasBackingAlias(views, i)));
    MEMORY_BASIC_INFORMATION region{};
    CHECK_TRUE(VirtualQuery(address, &region, sizeof(region)) != 0);
    CHECK_EQ(region.State, MEM_FREE);
  }
  CloseFileMappingHandle(section, name);
}

int main() {
  TestIntervals();
  TestNativeViews();
  return Finish();
}
