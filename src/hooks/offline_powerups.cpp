// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/offline_powerups.h"

#include <atomic>
#include <cstring>
#include <limits>

#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/hook.h>

#include "platform/guest_memory.h"

REX_EXTERN(__imp__sub_822C4B08);  // PowerupSelectPanel::GetCost
REX_EXTERN(__imp__sub_822C4F98);  // PowerupSelectPanel::IsLocked
REX_EXTERN(__imp__sub_822C6390);  // PowerupSelectPanel::RemovePowerupIfTooExpensive
REX_EXTERN(sub_822C5300);         // Update the guest purchase_total property.

namespace rb_blitz::offline_powerups {
namespace {

// The retail panel constructor (0x822C6570) binds the AppUserMgr singleton.
constexpr uint32_t kUserMgrSlot = 0x8284987C;
constexpr uint32_t kAppUserMgrVtable = 0x8201409C;
constexpr uint32_t kParticipatingUserOffset = 80;
constexpr uint32_t kOnlineOffset = 12;  // AppUserMgr::Handle, 0x821C8BD8.
constexpr uint32_t kTrialMgrSlot = 0x82805C80;  // Retail caller at 0x822CA5C8.
constexpr uint32_t kTrialModeOffset = 68;  // TrialMgr::GetTrialMode, 0x821CDCF0.
constexpr uint32_t kPowerupPanelVtable = 0x8203E7DC;
constexpr uint32_t kPanelUserMgrOffset = 60;
constexpr uint32_t kGuestPageSize = 4096;
constexpr size_t kSymbolBytes = [] {
  size_t length = 0;
  for (const auto& powerup : kSelectable) length = std::max(length, powerup.name.size());
  return length + 1;
}();

enum class RouteState : uint8_t {
  kUnavailable,
  kDisabled,
  kEnabled,
};

std::atomic<RouteState> route_state{RouteState::kUnavailable};

constexpr RouteState EnabledState(bool enabled) {
  return enabled ? RouteState::kEnabled : RouteState::kDisabled;
}

const uint8_t* GuestAddress(const uint8_t* base, uint32_t address) {
  return rex::memory::GuestPtr<const uint8_t*>(const_cast<uint8_t*>(base), address);
}

const uint8_t* ObjectFields(const uint8_t* base, uint32_t object, size_t bytes) {
  if (!object || object % alignof(uint32_t) ||
      object > std::numeric_limits<uint32_t>::max() - bytes) {
    return nullptr;
  }
  const auto* ptr = GuestAddress(base, object);
  const size_t first = std::min(bytes, size_t{kGuestPageSize - object % kGuestPageSize});
  if (!platform::GuestRangeReadable(ptr, first)) return nullptr;
  if (first < bytes) {
    const auto* next = GuestAddress(base, object + static_cast<uint32_t>(first));
    if (next != ptr + first || !platform::GuestRangeReadable(next, bytes - first)) {
      return nullptr;
    }
  }
  return ptr;
}

uint32_t Word(const uint8_t* object, uint32_t offset = 0) {
  return rex::memory::load_and_swap<uint32_t>(object + offset);
}

uint32_t OfflineUserMgr(const uint8_t* base) {
  if (!base || route_state.load(std::memory_order_acquire) != RouteState::kEnabled) return 0;
  // Readiness is applied for the loaded, fingerprinted retail image. The
  // singleton slots remain mapped for its lifetime. Their objects can change
  // during sign-in and are checked before reading guest fields.
  const auto manager = Word(base, kUserMgrSlot);
  const auto* fields = ObjectFields(base, manager, kParticipatingUserOffset + 4);
  if (!fields || Word(fields) != kAppUserMgrVtable) return 0;
  const auto* user = ObjectFields(base, Word(fields, kParticipatingUserOffset), kOnlineOffset + 1);
  const auto* trial = ObjectFields(base, Word(base, kTrialMgrSlot), kTrialModeOffset + 1);
  const bool full = trial && !trial[kTrialModeOffset];
  const bool online = user && user[kOnlineOffset];
  return CanRestore(full, true, user != nullptr, online) ? manager : 0;
}

bool ActivePanel(const uint8_t* base, uint32_t panel) {
  const auto manager = OfflineUserMgr(base);
  if (!manager) return false;
  const auto* fields = ObjectFields(base, panel, kPanelUserMgrOffset + 4);
  return fields && Word(fields) == kPowerupPanelVtable &&
         Word(fields, kPanelUserMgrOffset) == manager;
}

bool SelectableSymbol(const uint8_t* base, uint32_t symbol) {
  if (!symbol || symbol > std::numeric_limits<uint32_t>::max() - kSymbolBytes) return false;
  // A Symbol argument is the guest's interned string pointer. Check both
  // mappings if a name crosses a page boundary.
  char name[kSymbolBytes];
  size_t size = 0;
  while (size < sizeof(name)) {
    const auto address = symbol + static_cast<uint32_t>(size);
    const auto* ptr = GuestAddress(base, address);
    const auto count = std::min(sizeof(name) - size, size_t{kGuestPageSize - address % kGuestPageSize});
    if (!platform::GuestRangeReadable(ptr, count)) return false;
    if (const auto* end = static_cast<const uint8_t*>(std::memchr(ptr, 0, count))) {
      const size_t tail = static_cast<size_t>(end - ptr);
      std::memcpy(name + size, ptr, tail);
      return Selectable(std::string_view(name, size + tail));
    }
    std::memcpy(name + size, ptr, count);
    size += count;
  }
  return false;
}

}  // namespace

void ConfigureRoutes(bool ready, bool enabled) {
  route_state.store(ready ? EnabledState(enabled) : RouteState::kUnavailable,
                    std::memory_order_release);
}

bool RoutesReady() {
  return route_state.load(std::memory_order_acquire) != RouteState::kUnavailable;
}

bool SetEnabled(bool enabled) {
  auto state = route_state.load(std::memory_order_acquire);
  while (state != RouteState::kUnavailable) {
    if (route_state.compare_exchange_weak(state, EnabledState(enabled),
                                         std::memory_order_acq_rel)) return true;
  }
  return false;
}

bool Active(const uint8_t* base) {
  return OfflineUserMgr(base) != 0;
}

}  // namespace rb_blitz::offline_powerups

REX_HOOK_RAW(sub_822C4B08) {
  using namespace rb_blitz::offline_powerups;
  if (ActivePanel(base, ctx.r3.u32) && SelectableSymbol(base, ctx.r4.u32)) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_822C4B08(ctx, base);
}

REX_HOOK_RAW(sub_822C4F98) {
  using namespace rb_blitz::offline_powerups;
  if (ActivePanel(base, ctx.r3.u32) && SelectableSymbol(base, ctx.r4.u32)) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_822C4F98(ctx, base);
}

REX_HOOK_RAW(sub_822C6390) {
  if (rb_blitz::offline_powerups::ActivePanel(base, ctx.r3.u32)) {
    // The retail affordability check reads the previous total before updating
    // it. Recompute from the current prices before it can clear the selection.
    sub_822C5300(ctx, base);
    return;
  }
  __imp__sub_822C6390(ctx, base);
}
