// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "hooks/offline_powerups.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

#include <rex/memory/endian.h>
#include <rex/memory/virtual_memory.h>
#include <rex/ppc/hook.h>

REX_EXTERN(sub_822C4B08);
REX_EXTERN(sub_822C4F98);
REX_EXTERN(sub_822C6390);

namespace {

constexpr uint32_t kUserMgrSlot = 0x8284987C;
// Reconstruct the retail lis/lwz address at 0x822CA5C8 independently of the hook.
constexpr uint32_t kTrialMgrSlot = (uint32_t(uint16_t(-32128)) << 16) + 23680;
constexpr uint32_t kHeap = 0x40000000;
constexpr uint32_t kPanel = kHeap + 0x100;
constexpr uint32_t kUserMgr = kHeap + 0x200;
constexpr uint32_t kTrialMgr = kHeap + 0x300;
constexpr uint32_t kUser = kHeap + 0x400;
constexpr uint32_t kEquipped = kHeap + 0x500;
constexpr uint32_t kNames = kHeap + 0x600;
constexpr uint32_t kCurrency = kHeap + 0x800;
constexpr uint32_t kUnmapped = kHeap + 0x100000;
constexpr size_t kGuestSize = 0x82850000;
constexpr uint32_t kOriginalCost = 90;
constexpr std::array<std::string_view, 16> kNamesInRetail{
    "overdrive", "autoplay", "ripple", "grenade", "jackpot", "plasma", "mine",
    "firestarter", "arkanoid", "pursuit", "synchrony", "bonus_drums", "bonus_bass",
    "bonus_guitar", "bonus_vocals", "bonus_keys"};

struct Calls {
  unsigned costs = 0;
  unsigned locks = 0;
  unsigned removals = 0;
  unsigned refreshes = 0;
  uint32_t total = 270;
} calls;

struct GuestMemory {
  using Allocation = rex::memory::AllocationType;
  using Access = rex::memory::PageAccess;
  uint8_t* base = static_cast<uint8_t*>(
      rex::memory::AllocFixed(nullptr, kGuestSize, Allocation::kReserve, Access::kNoAccess));

  ~GuestMemory() {
    if (base) rex::memory::DeallocFixed(base, kGuestSize, rex::memory::DeallocationType::kRelease);
  }
  bool Commit(uint32_t address, size_t bytes = 1) const {
    const size_t page = rex::memory::GetPageSize();
    const size_t start = address - address % page;
    const size_t end = (address + bytes + page - 1) / page * page;
    return rex::memory::AllocFixed(base + start, end - start, Allocation::kCommit,
                                   Access::kReadWrite) == base + start;
  }
};

void Put(uint8_t* base, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap(base + address, value);
}

uint32_t Get(const uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(base + address);
}

uint32_t PutName(uint8_t* base, uint32_t address, std::string_view name) {
  std::memcpy(base + address, name.data(), name.size());
  base[address + name.size()] = 0;
  return address;
}

bool IsNone(const uint8_t* base, uint32_t symbol) {
  return symbol && symbol != kUnmapped &&
         std::string_view(reinterpret_cast<const char*>(base + symbol)) == "none";
}

using Hook = void (*)(PPCContext&, uint8_t*);
uint32_t Call(Hook hook, uint8_t* base, uint32_t symbol = 0) {
  PPCContext ctx{};
  ctx.r3.u32 = kPanel;
  ctx.r4.u32 = symbol;
  ctx.r31.u32 = 0xA1B2C3D4;
  ctx.lr = 0x822C7370;
  hook(ctx, base);
  CHECK_EQ(ctx.r31.u32, 0xA1B2C3D4);
  CHECK_EQ(ctx.lr, 0x822C7370);
  return ctx.r3.u32;
}

}  // namespace

extern "C" REX_FUNC(__imp__sub_822C4B08) {
  ++calls.costs;
  CHECK_EQ(ctx.r3.u32, kPanel);
  ctx.r3.u64 = IsNone(base, ctx.r4.u32) ? 0 : kOriginalCost;
}

extern "C" REX_FUNC(__imp__sub_822C4F98) {
  ++calls.locks;
  CHECK_EQ(ctx.r3.u32, kPanel);
  ctx.r3.u64 = IsNone(base, ctx.r4.u32) ? 0 : 1;
}

extern "C" REX_FUNC(__imp__sub_822C6390) {
  CHECK_EQ(ctx.r3.u32, kPanel);
  ++calls.removals;
}

extern "C" REX_FUNC(sub_822C5300) {
  CHECK_EQ(ctx.r3.u32, kPanel);
  ++calls.refreshes;
  calls.total = 0;
  const auto begin = Get(base, ctx.r3.u32 + 68);
  const auto end = Get(base, ctx.r3.u32 + 72);
  CHECK_EQ(begin, kEquipped);
  CHECK_EQ(end, kEquipped + 12);
  for (auto at = begin; at < end; at += 4) {
    calls.total += Call(sub_822C4B08, base, Get(base, at));
  }
}

int main() {
  using namespace rb_blitz::test;
  namespace powerups = rb_blitz::offline_powerups;

  BeginCase("boot eligibility requires full retail content and a normal launch");
  using rb_blitz::profile::LaunchTarget;
  CHECK_TRUE(powerups::Eligible(LaunchTarget::kCommon, true, true, false));
  CHECK_FALSE(powerups::Eligible(LaunchTarget::kCommon, false, true, false));
  CHECK_FALSE(powerups::Eligible(LaunchTarget::kCommon, true, false, false));
  CHECK_FALSE(powerups::Eligible(LaunchTarget::kCommon, true, true, true));
  CHECK_FALSE(powerups::Eligible(LaunchTarget::kUltimate, true, true, false));
  CHECK_FALSE(powerups::Eligible(LaunchTarget::kDemo, true, true, false));

  BeginCase("commit isolated retail objects and symbols");
  const GuestMemory guest;
  if (!guest.base || !guest.Commit(kUserMgrSlot, 4) || !guest.Commit(kTrialMgrSlot, 4) ||
      !guest.Commit(kHeap, 8192)) {
    CHECK_TRUE(false);
    return Finish();
  }
  auto* base = guest.base;
  Put(base, kUserMgrSlot, kUserMgr);
  Put(base, kTrialMgrSlot, kTrialMgr);
  Put(base, kUserMgr, 0x8201409C);
  Put(base, kUserMgr + 80, kUser);
  Put(base, kUser + 8, kCurrency);
  Put(base, kPanel, 0x8203E7DC);
  Put(base, kPanel + 60, kUserMgr);
  Put(base, kPanel + 68, kEquipped);
  Put(base, kPanel + 72, kEquipped + 12);

  std::array<uint32_t, kNamesInRetail.size()> names{};
  for (size_t index = 0; index < names.size(); ++index) {
    names[index] = PutName(base, kNames + static_cast<uint32_t>(index) * 16, kNamesInRetail[index]);
  }
  const auto none = PutName(base, kNames + 256, "none");
  const auto upgrade = PutName(base, kNames + 272, "drum_solo");
  const auto unknown = PutName(base, kNames + 288, "other_powerup");
  const auto cross_page = PutName(base, kHeap + 4092, "bonus_guitar");

  BeginCase("disabled, signed-out, online and trial sessions follow retail");
  auto original = [&] {
    CHECK_FALSE(powerups::Active(base));
    CHECK_EQ(Call(sub_822C4B08, base, names[0]), kOriginalCost);
    CHECK_EQ(Call(sub_822C4F98, base, names[0]), 1);
    Call(sub_822C6390, base);
  };
  powerups::ConfigureRoutes(false, true);
  CHECK_FALSE(powerups::RoutesReady());
  CHECK_FALSE(powerups::SetEnabled(true));
  original();
  powerups::ConfigureRoutes(true, true);
  Put(base, kUserMgr + 80, 0);
  original();
  Put(base, kUserMgr + 80, kUser);
  base[kUser + 12] = 1;
  original();
  base[kUser + 12] = 0;
  base[kTrialMgr + 68] = 1;
  original();
  base[kTrialMgr + 68] = 0;
  Put(base, kTrialMgrSlot, 0);
  original();
  Put(base, kTrialMgrSlot, kTrialMgr);
  Put(base, kUserMgrSlot, kUnmapped);
  original();
  Put(base, kUserMgrSlot, kUserMgr);
  CHECK_EQ(calls.removals, 6);
  CHECK_EQ(calls.refreshes, 0);

  BeginCase("all retail choices are free and unlocked with zero coins and cred");
  CHECK_TRUE(powerups::Active(base));
  CHECK_EQ(Get(base, kCurrency), 0);
  CHECK_EQ(Get(base, kCurrency + 4), 0);
  const auto original_costs = calls.costs;
  const auto original_locks = calls.locks;
  for (const auto symbol : names) {
    CHECK_EQ(Call(sub_822C4B08, base, symbol), 0);
    CHECK_EQ(Call(sub_822C4F98, base, symbol), 0);
  }
  CHECK_EQ(Call(sub_822C4B08, base, cross_page), 0);
  CHECK_EQ(Call(sub_822C4F98, base, cross_page), 0);
  CHECK_EQ(calls.costs, original_costs);
  CHECK_EQ(calls.locks, original_locks);

  BeginCase("none, upgrade, unknown and unmapped symbols keep the retail path");
  CHECK_EQ(Call(sub_822C4B08, base, none), 0);
  CHECK_EQ(Call(sub_822C4F98, base, none), 0);
  for (const auto symbol : {upgrade, unknown, kUnmapped}) {
    CHECK_EQ(Call(sub_822C4B08, base, symbol), kOriginalCost);
    CHECK_EQ(Call(sub_822C4F98, base, symbol), 1);
  }
  CHECK_EQ(calls.costs, original_costs + 4);
  CHECK_EQ(calls.locks, original_locks + 4);

  BeginCase("retail panel shape and participating manager must match");
  Put(base, kPanel, 0x8203E744);
  CHECK_EQ(Call(sub_822C4B08, base, names[0]), kOriginalCost);
  Put(base, kPanel, 0x8203E7DC);
  Put(base, kPanel + 60, 0);
  CHECK_EQ(Call(sub_822C4F98, base, names[0]), 1);
  Put(base, kPanel + 60, kUserMgr);

  BeginCase("equipment retention refreshes a stale total without mutating objects");
  Put(base, kEquipped, names[0]);
  Put(base, kEquipped + 4, names[6]);
  Put(base, kEquipped + 8, names[10]);
  std::array<uint8_t, 4096> snapshot{};
  std::memcpy(snapshot.data(), base + kHeap, snapshot.size());
  Call(sub_822C6390, base);
  CHECK_EQ(calls.total, 0);
  CHECK_EQ(calls.removals, 6);
  CHECK_EQ(calls.refreshes, 1);
  CHECK_MEM_EQ(base + kHeap, snapshot.data(), snapshot.size());

  Put(base, kEquipped + 4, none);
  Call(sub_822C6390, base);
  CHECK_EQ(calls.total, 0);
  CHECK_EQ(calls.refreshes, 2);
  CHECK_EQ(Get(base, kEquipped + 4), none);

  BeginCase("policy follows a new participating user after session initialization");
  const auto new_user = kUser + 0x40;
  Put(base, new_user + 8, kCurrency);
  Put(base, kUserMgr + 80, new_user);
  CHECK_TRUE(powerups::Active(base));
  CHECK_EQ(Call(sub_822C4F98, base, names[10]), 0);
  powerups::ConfigureRoutes(false, false);
  CHECK_FALSE(powerups::Active(base));
  CHECK_EQ(Call(sub_822C4F98, base, names[10]), 1);

  BeginCase("a mounted Off route toggles on, off, and on for the same retail session");
  powerups::ConfigureRoutes(true, false);
  CHECK_TRUE(powerups::RoutesReady());
  CHECK_FALSE(powerups::Active(base));
  CHECK_EQ(Call(sub_822C4B08, base, names[10]), kOriginalCost);
  CHECK_EQ(Call(sub_822C4F98, base, names[10]), 1);
  CHECK_TRUE(powerups::SetEnabled(true));
  CHECK_TRUE(powerups::Active(base));
  CHECK_EQ(Call(sub_822C4B08, base, names[10]), 0);
  CHECK_EQ(Call(sub_822C4F98, base, names[10]), 0);
  std::memcpy(snapshot.data(), base + kHeap, snapshot.size());
  CHECK_TRUE(powerups::SetEnabled(false));
  CHECK_FALSE(powerups::Active(base));
  CHECK_EQ(Call(sub_822C4B08, base, names[10]), kOriginalCost);
  CHECK_EQ(Call(sub_822C4F98, base, names[10]), 1);
  CHECK_MEM_EQ(base + kHeap, snapshot.data(), snapshot.size());
  CHECK_TRUE(powerups::SetEnabled(true));
  base[new_user + 12] = 1;
  CHECK_FALSE(powerups::Active(base));
  base[new_user + 12] = 0;
  CHECK_TRUE(powerups::Active(base));

  return Finish();
}
