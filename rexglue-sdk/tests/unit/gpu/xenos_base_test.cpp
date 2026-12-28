/**
 * @file        tests/unit/gpu/xenos_base_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

#include <rex/gpu/xenos_event_write_wait.h>
#include <rex/logging/log_category.h>
#include <rex/xenos/register.h>
#include <rex/xenos/format.h>
#include <rex/xenos/packet.h>

#include "fake_driver_context.h"
#include "fake_title_context.h"
#include "gpu/xenos/null/null_xenos_graphics_driver.h"
#include "gpu/xenos/pipeline/render_target/compact_height.h"
#include "gpu/xenos/register_metadata.h"
#include "gpu/xenos/shader_constant_write.h"
#include "gpu/xenos/shared_memory.h"
#include "test_memory.h"

namespace {

using rex::test::FakeDriverContext;
using rex::test::FakeTitleContext;

struct Fixture {
  Fixture() { rex::test::ReleaseTestMemory(); }
  ~Fixture() { rex::test::ReleaseTestMemory(); }
};

constexpr rex::u32 kWritePointerRegister = 0x01C5;

void Put(rex::kernel::GuestAddressSpace& memory, rex::u32 physical, rex::u32 value) {
  *memory.TranslatePhysical<be_u32*>(physical) = value;
}

rex::u32 Get(rex::kernel::GuestAddressSpace& memory, rex::u32 physical) {
  return memory.TranslatePhysical<const be_u32*>(physical)->Load(std::memory_order_acquire);
}

template <typename Done>
bool WaitFor(Done done) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!done() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return done();
}

struct Ring {
  rex::u32 base = 0;
  rex::u32 writeback = 0;
  rex::u32 target = 0;
  rex::u32 count = 0;
};

Ring Submit(rex::kernel::GuestAddressSpace& memory, rex::gpu::null::NullXenosGraphicsDriver& driver,
            rex::xenos::Endian endian) {
  const rex::u32 block = memory.SystemHeapAlloc(0x2000, 0x1000, rex::kernel::kSystemHeapPhysical);
  Ring ring;
  ring.base = memory.GetPhysicalAddress(block);
  ring.writeback = ring.base + 0x1000;
  ring.target = ring.base + 0x1100;
  const auto swap = std::to_underlying(endian);
  const rex::u32 packets[] = {
      rex::xenos::BuildPacketType3(rex::xenos::PM4_MEM_WRITE, 2),
      ring.target | swap,
      0xCAFEF00D,
      rex::xenos::BuildPacketType3(rex::xenos::PM4_EVENT_WRITE_SHD, 3),
      0,
      (ring.target + 4) | swap,
      0x12345678,
  };
  ring.count = static_cast<rex::u32>(std::size(packets));
  for (rex::u32 i = 0; i < ring.count; ++i) {
    Put(memory, ring.base + i * 4, packets[i]);
  }
  driver.InitializeRingBuffer(ring.base, 9);
  driver.EnableReadPointerWriteBack(ring.writeback, 6);
  driver.WriteRegister(kWritePointerRegister, ring.count);
  return ring;
}

class TestSharedMemory final : public rex::gpu::SharedMemory {
 public:
  explicit TestSharedMemory(FakeTitleContext& title) : SharedMemory(title, title) {
    InitializeCommon();
  }

  rex::u32 uploads = 0;
  std::vector<std::pair<rex::u32, rex::u32>> last_upload;
  rex::u32 page_size() const { return 1u << GetPageSizeLog2(); }

 protected:
  bool UploadRanges(const std::vector<std::pair<rex::u32, rex::u32>>& ranges) override {
    ++uploads;
    last_upload = ranges;
    for (const auto& [start, count] : ranges) {
      MarkRangeValid(start << GetPageSizeLog2(), count << GetPageSizeLog2(), false);
    }
    return true;
  }
};

}  // namespace

REX_TEST_CASE_METHOD(Fixture, "null command processor runs a ring", "[gpu][xenos]") {
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, title));

  const Ring ring = Submit(memory, driver, rex::xenos::Endian::k8in32);
  CHECK(WaitFor([&] { return Get(memory, ring.writeback) == ring.count; }));
  CHECK(Get(memory, ring.target) == 0xCAFEF00D);
  CHECK(Get(memory, ring.target + 4) == 0x12345678);

  driver.DetachTitle();
  driver.Shutdown();
}

REX_TEST_CASE("Register write metadata covers the full Xenos register table", "[gpu][xenos]") {
  using rex::xenos::RegisterFile;
  for (u32 index = 0; index < RegisterFile::kRegisterCount + 1; ++index) {
    CAPTURE(index);
    CHECK(rex::gpu::HasXenosRegisterMetadata(index) ==
          (RegisterFile::GetRegisterInfo(index) != nullptr));
  }
  CHECK_FALSE(rex::gpu::HasXenosRegisterMetadata(UINT32_MAX));
}

REX_TEST_CASE_METHOD(Fixture, "Type-0 register ranges preserve ring wrap and repeated writes",
                     "[gpu][xenos]") {
  using rex::xenos::BuildPacketType0;
  using rex::xenos::Register;
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, title));

  constexpr u32 kRingSizeLog2 = 5;
  constexpr u32 kRingWords = (1u << (kRingSizeLog2 + 3)) / sizeof(u32);
  const u32 block = memory.SystemHeapAlloc(0x2000, 0x1000, rex::kernel::kSystemHeapPhysical);
  REQUIRE(block);
  const u32 ring = memory.GetPhysicalAddress(block);
  const u32 writeback = ring + 0x1000, scratch = ring + 0x1100;
  driver.InitializeRingBuffer(ring, kRingSizeLog2);
  driver.EnableReadPointerWriteBack(writeback, 6);

  for (u32 i = 0; i < kRingWords - 3; ++i) {
    Put(memory, ring + i * 4, rex::xenos::BuildPacketType2());
  }
  driver.WriteRegister(kWritePointerRegister, kRingWords - 3);
  REQUIRE(WaitFor([&] { return Get(memory, writeback) == kRingWords - 3; }));

  const u32 packets[] = {
      BuildPacketType0(std::to_underlying(Register::SHADER_CONSTANT_000_X), 4),
      0x80000000, 0x7FC05678, 0x01234567, 0xFEDCBA98,
      BuildPacketType0(std::to_underlying(Register::SCRATCH_ADDR), 1), scratch,
      BuildPacketType0(std::to_underlying(Register::SCRATCH_UMSK), 1), 1,
      BuildPacketType0(std::to_underlying(Register::SCRATCH_REG0), 3, true), 7, 9, 13,
  };
  for (u32 i = 0; i < std::size(packets); ++i) {
    Put(memory, ring + ((kRingWords - 3 + i) % kRingWords) * 4, packets[i]);
  }
  const u32 end = std::size(packets) - 3;
  driver.WriteRegister(kWritePointerRegister, end);
  REQUIRE(WaitFor([&] { return Get(memory, writeback) == end; }));
  CHECK(driver.ReadRegister(std::to_underlying(Register::SHADER_CONSTANT_000_X)) == 0x80000000);
  CHECK(driver.ReadRegister(std::to_underlying(Register::SHADER_CONSTANT_000_Y)) == 0x7FC05678);
  CHECK(driver.ReadRegister(std::to_underlying(Register::SHADER_CONSTANT_000_Z)) == 0x01234567);
  CHECK(driver.ReadRegister(std::to_underlying(Register::SHADER_CONSTANT_000_W)) == 0xFEDCBA98);

  const auto stores = title.GetStores();
  std::vector<u32> scratch_writes;
  for (const auto& store : stores) {
    if (store.address == scratch) scratch_writes.push_back(store.value);
  }
  CHECK(scratch_writes == std::vector<u32>{7, 9, 13});
  driver.DetachTitle();
  driver.Shutdown();
}

REX_TEST_CASE_METHOD(Fixture, "fence write is release ordered", "[gpu][xenos]") {
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, title));

  const Ring ring = Submit(memory, driver, rex::xenos::Endian::k8in32);
  REQUIRE(WaitFor([&] { return Get(memory, ring.writeback) == ring.count; }));
  driver.DetachTitle();

  const auto stores = title.GetStores();
  const rex::u32 fence_address = ring.target + 4;
  const auto fence = std::ranges::find_if(
      stores, [&](const FakeTitleContext::Store& store) { return store.address == fence_address; });
  REQUIRE(fence != stores.end());
  CHECK(fence->value == 0x12345678);
  const auto writeback = std::ranges::find_if(stores, [&](const FakeTitleContext::Store& store) {
    return store.address == ring.writeback && store.value == ring.count;
  });
  REQUIRE(writeback != stores.end());
  CHECK(writeback->value == ring.count);
  CHECK(fence < writeback);
  driver.Shutdown();
}

REX_TEST_CASE_METHOD(Fixture, "write listener invalidates shared memory", "[gpu][xenos]") {
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  TestSharedMemory shared(title);
  REQUIRE(title.listeners.size() == 1);

  constexpr rex::u32 kStart = 0x10000;
  constexpr rex::u32 kLength = 0x1000;
  REQUIRE(shared.RequestRange(kStart, kLength));
  CHECK(shared.uploads == 1);
  REQUIRE(shared.RequestRange(kStart, kLength));
  CHECK(shared.uploads == 1);

  title.listeners[0]->OnPhysicalWrite({kStart, kLength}, true);
  REQUIRE(shared.RequestRange(kStart, kLength));
  CHECK(shared.uploads == 2);
}

REX_TEST_CASE_METHOD(Fixture, "scaled resolve preserves shared memory upload and write watching",
                     "[gpu][xenos]") {
  using rex::gpu::SharedMemory;
  FakeTitleContext title(rex::test::GetTestMemory());
  TestSharedMemory shared(title);
  const rex::u32 page = shared.page_size();
  const rex::u32 resolve = 17 * page;
  const rex::u32 geometry = resolve + page / 2;
  const rex::u32 canonical = resolve + page;

  const auto publish = [&] {
    shared.RangeWrittenByGPU(resolve, page / 2, nullptr,
                             SharedMemory::GpuWriteTarget::kScaledResolve);
  };
  publish();
  REQUIRE(shared.RequestRange(geometry, 16));
  CHECK(shared.uploads == 1);

  publish();
  REQUIRE(shared.RequestRange(geometry, 16));
  CHECK(shared.uploads == 1);
  shared.SetSystemPageFlagsValidWithGPUDataWritten();
  REQUIRE(shared.RequestRange(geometry, 16));
  CHECK(shared.uploads == 2);

  REQUIRE(shared.RequestRange(canonical, page));
  shared.RangeWrittenByGPU(canonical, page);
  shared.SetSystemPageFlagsValidWithGPUDataWritten();
  REQUIRE(shared.RequestRange(canonical, page));
  CHECK(shared.uploads == 3);

  auto lock = shared.AcquireLock();
  const auto before = title.listeners[0]->OnPhysicalWrite({resolve - page, 16}, false);
  CHECK(before.address + before.length == resolve);
  const auto at_resolve = title.listeners[0]->OnPhysicalWrite({geometry, 16}, true);
  CHECK(at_resolve.address == resolve);
  CHECK(at_resolve.length == page);
  const auto after = title.listeners[0]->OnPhysicalWrite({resolve - page, 16}, false);
  CHECK(after.address + after.length == canonical);
}

REX_TEST_CASE_METHOD(Fixture, "resolve retains only its live refreshed image watch", "[gpu][xenos]") {
  using rex::gpu::SharedMemory;
  FakeTitleContext title(rex::test::GetTestMemory());
  TestSharedMemory shared(title);
  const rex::u32 page = shared.page_size();
  const rex::u32 start = 17 * page;
  struct Observer {
    SharedMemory::WatchHandle handle = nullptr;
    unsigned gpu_writes = 0;
    unsigned cpu_writes = 0;
  } refreshed, alias, neighbor;

  auto watch = [&](Observer& observer, rex::u32 address, rex::u32 length) {
    auto lock = shared.AcquireLock();
    observer.handle = shared.WatchMemoryRange(
        lock, address, length,
        [](void*, void* data, rex::u64, bool by_gpu) {
          auto& state = *static_cast<Observer*>(data);
          state.handle = nullptr;
          ++(by_gpu ? state.gpu_writes : state.cpu_writes);
        },
        nullptr, &observer, 0);
    REQUIRE(observer.handle);
  };

  REQUIRE(shared.RequestRange(start, 3 * page));
  watch(refreshed, start, 2 * page);
  watch(alias, start, page);
  watch(neighbor, start + 2 * page, page);
  shared.RangeWrittenByGPU(start, 2 * page, &refreshed.handle);
  CHECK(refreshed.handle);
  CHECK(refreshed.gpu_writes == 0);
  CHECK(alias.handle == nullptr);
  CHECK(alias.gpu_writes == 1);
  CHECK(neighbor.handle);

  shared.RangeWrittenByGPU(start, page, &refreshed.handle);
  CHECK(refreshed.handle == nullptr);
  CHECK(refreshed.gpu_writes == 1);
  watch(refreshed, start, 2 * page);
  {
    auto lock = shared.AcquireLock();
    title.listeners[0]->OnPhysicalWrite({start, page}, true);
  }
  CHECK(refreshed.handle == nullptr);
  CHECK(refreshed.cpu_writes == 1);
  shared.RangeWrittenByGPU(start, 2 * page, &refreshed.handle);
  CHECK(refreshed.handle == nullptr);
  CHECK(refreshed.gpu_writes == 1);
  CHECK(neighbor.handle);
  shared.UnwatchMemoryRange(neighbor.handle);
}

REX_TEST_CASE_METHOD(Fixture, "shared memory unions requested pages before upload", "[gpu][xenos]") {
  FakeTitleContext title(rex::test::GetTestMemory());
  TestSharedMemory shared(title);
  const rex::u32 page = shared.page_size();
  const std::pair<rex::u32, rex::u32> valid[] = {
      {8 * page + 3, 20}, {4 * page + 31, 8}, {9 * page - 1, 2},
      {4 * page + 1, 1}, {UINT32_MAX, 0}, {5 * page + 3, 1},
  };
  const std::pair<rex::u32, rex::u32> invalid[] = {
      {4 * page, 2}, {rex::gpu::SharedMemory::kBufferSize - 1, 2},
  };
  CHECK_FALSE(shared.RequestRanges(invalid, std::size(invalid)));
  CHECK_FALSE(shared.RequestRange(rex::gpu::SharedMemory::kBufferSize, 1));
  CHECK(shared.RequestRange(UINT32_MAX, 0));
  CHECK(shared.uploads == 0);
  REQUIRE(shared.RequestRanges(valid, std::size(valid)));
  CHECK(shared.uploads == 1);
  CHECK(shared.last_upload == (std::vector<std::pair<rex::u32, rex::u32>>{{4, 2}, {8, 2}}));
  REQUIRE(shared.RequestRange(4 * page + 1, 1));
  REQUIRE(shared.RequestRanges(valid, std::size(valid)));
  CHECK(shared.uploads == 1);

  title.listeners[0]->OnPhysicalWrite({4 * page + 1, 1}, true);
  REQUIRE(shared.RequestRanges(valid, std::size(valid)));
  CHECK(shared.uploads == 2);
  CHECK(shared.last_upload == (std::vector<std::pair<rex::u32, rex::u32>>{{4, 1}}));
}

namespace {

struct WaitRings {
  rex::u32 first = 0;
  rex::u32 first_count = 0;
  rex::u32 second = 0;
  rex::u32 second_count = 0;
  rex::u32 gate = 0;
  rex::u32 first_marker = 0;
  rex::u32 second_marker = 0;
};

// The first ring waits on memory the second step writes, then stores a marker. The second ring only
// stores a marker.
WaitRings BuildWaitRings(rex::kernel::GuestAddressSpace& memory) {
  const rex::u32 block = memory.SystemHeapAlloc(0x2000, 0x1000, rex::kernel::kSystemHeapPhysical);
  WaitRings rings;
  const rex::u32 base = memory.GetPhysicalAddress(block);
  rings.first = base;
  rings.second = base + 0x400;
  rings.gate = base + 0x1200;
  rings.first_marker = base + 0x1100;
  rings.second_marker = base + 0x1104;
  const auto swap = std::to_underlying(rex::xenos::Endian::k8in32);
  const rex::u32 first[] = {
      rex::xenos::BuildPacketType3(rex::xenos::PM4_WAIT_REG_MEM, 5),
      0x13,
      rings.gate | swap,
      1,
      0xFFFFFFFF,
      0x0A,
      rex::xenos::BuildPacketType3(rex::xenos::PM4_MEM_WRITE, 2),
      rings.first_marker | swap,
      0x11111111,
  };
  const rex::u32 second[] = {
      rex::xenos::BuildPacketType3(rex::xenos::PM4_MEM_WRITE, 2),
      rings.second_marker | swap,
      0x22222222,
  };
  rings.first_count = static_cast<rex::u32>(std::size(first));
  rings.second_count = static_cast<rex::u32>(std::size(second));
  for (rex::u32 i = 0; i < rings.first_count; ++i) {
    Put(memory, rings.first + i * 4, first[i]);
  }
  for (rex::u32 i = 0; i < rings.second_count; ++i) {
    Put(memory, rings.second + i * 4, second[i]);
  }
  return rings;
}

}  // namespace

REX_TEST_CASE_METHOD(Fixture,
                     "a ring buffer set up while the processor waits on memory does not block the "
                     "caller",
                     "[gpu][xenos]") {
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, title));

  const WaitRings rings = BuildWaitRings(memory);
  driver.InitializeRingBuffer(rings.first, 9);
  driver.WriteRegister(kWritePointerRegister, rings.first_count);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  std::atomic<bool> returned{false};
  std::thread guest([&] {
    driver.InitializeRingBuffer(rings.second, 9);
    returned.store(true);
    Put(memory, rings.gate, 1);
  });
  const bool call_returned = WaitFor([&] { return returned.load(); });
  CHECK(call_returned);
  if (!call_returned) {
    Put(memory, rings.gate, 1);
  }
  guest.join();
  CHECK(WaitFor([&] { return Get(memory, rings.first_marker) == 0x11111111; }));

  driver.DetachTitle();
  driver.Shutdown();
}

REX_TEST_CASE_METHOD(Fixture,
                     "a ring buffer set up during a memory wait applies before the next packet",
                     "[gpu][xenos]") {
  auto& memory = rex::test::GetTestMemory();
  FakeTitleContext title(memory);
  FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, title));

  const WaitRings rings = BuildWaitRings(memory);
  driver.InitializeRingBuffer(rings.first, 9);
  driver.WriteRegister(kWritePointerRegister, rings.first_count);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  driver.InitializeRingBuffer(rings.second, 9);
  driver.WriteRegister(kWritePointerRegister, rings.second_count);
  Put(memory, rings.gate, 1);

  CHECK(WaitFor([&] { return Get(memory, rings.first_marker) == 0x11111111; }));
  CHECK(WaitFor([&] { return Get(memory, rings.second_marker) == 0x22222222; }));

  driver.DetachTitle();
  driver.Shutdown();
}

REX_TEST_CASE("shader constant comparison preserves changed packet bits", "[gpu][xenos]") {
  using rex::u32;
  using rex::gpu::ShaderConstantRangeUnchanged;
  const std::array<u32, 9> registers{0x80000000u, 0x7FC00001u, 1u, 2u, 3u,
                                     4u, 0xFFFFFFFFu, 32768u, 65535u};
  std::array<u32, 9> packet;
  std::ranges::transform(registers, packet.begin(), [](u32 word) { return std::byteswap(word); });
  for (size_t offset = 0; offset < registers.size(); ++offset) {
    const size_t count = registers.size() - offset;
    CHECK(ShaderConstantRangeUnchanged(registers.data() + offset, packet.data() + offset, count));
  }
  for (size_t i = 0; i < packet.size(); ++i) {
    packet[i] ^= std::byteswap(1u);
    CHECK_FALSE(ShaderConstantRangeUnchanged(registers.data(), packet.data(), packet.size()));
    // An adjacent packet write outside this range cannot invalidate it.
    CHECK(ShaderConstantRangeUnchanged(registers.data(), packet.data(), i));
    packet[i] ^= std::byteswap(1u);
  }
  packet[0] = 0;
  CHECK_FALSE(ShaderConstantRangeUnchanged(registers.data(), packet.data(), 1));
  CHECK(ShaderConstantRangeUnchanged(nullptr, nullptr, 0));
}

REX_TEST_CASE("Xenos event waits recheck the exact published word", "[gpu][xenos]") {
  using rex::gpu::EnableXenosEventWriteWaits;
  using rex::gpu::NotifyXenosEventWrite;
  using rex::gpu::WaitForXenosEventWrite;
  using Result = rex::gpu::XenosEventWriteWaitResult;
  using namespace std::chrono_literals;
  constexpr rex::u32 cursor = 0x12340;
  rex::be_u32 observed(0x12345678u);

  EnableXenosEventWriteWaits();
  CHECK(WaitForXenosEventWrite(cursor + 1, observed, 0) == Result::kUnsupported);
  CHECK(WaitForXenosEventWrite(cursor, observed, 0) == Result::kAlreadyChanged);
  CHECK(WaitForXenosEventWrite(cursor, observed, 0x12345678u) == Result::kTimeout);
  CHECK_FALSE(NotifyXenosEventWrite(cursor));

  std::atomic<bool> observed_registration{false};
  std::atomic<bool> matched_wrong_address{false};
  std::jthread publisher([&] {
    const auto deadline = std::chrono::steady_clock::now() + 100ms;
    while (std::chrono::steady_clock::now() < deadline) {
      if (NotifyXenosEventWrite(cursor + 60)) {
        matched_wrong_address.store(true);
      }
      if (NotifyXenosEventWrite(cursor)) {
        observed_registration.store(true);
        observed.Store(0xCAFEBABEu, std::memory_order_release);
        NotifyXenosEventWrite(cursor);
        return;
      }
      std::this_thread::yield();
    }
  });
  CHECK(WaitForXenosEventWrite(cursor, observed, 0x12345678u, 150ms) == Result::kSignaled);
  publisher.join();
  CHECK(observed_registration.load());
  CHECK_FALSE(matched_wrong_address.load());
  CHECK_FALSE(NotifyXenosEventWrite(cursor));
}

REX_TEST_CASE("Compact attachment capacity follows draws and owned tile rows", "[gpu][xenos]") {
  using rex::gpu::AttachmentDrawHeight;
  using rex::gpu::CompactAttachmentHeight;
  using rex::gpu::CompactAttachmentOwnerHeight;
  constexpr rex::u32 logical_height = 2048;
  constexpr rex::u32 pitch = 16;

  // A 1280 x 544 resolve clear covers 34 rows of 16 tiles.
  const auto clear_height = CompactAttachmentOwnerHeight(544, pitch);
  REQUIRE(clear_height == 544);
  const auto compact_height = CompactAttachmentHeight(logical_height, clear_height);
  CHECK(compact_height == 640);
  CHECK(CompactAttachmentHeight(logical_height, 640, compact_height) == 640);
  CHECK(CompactAttachmentHeight(logical_height, 641, compact_height) == logical_height);
  CHECK(CompactAttachmentHeight(logical_height, 640, compact_height, false) == 640);
  CHECK(CompactAttachmentHeight(logical_height, 641, compact_height, false) == 768);
  CHECK(CompactAttachmentHeight(720, 704, compact_height, false) == 720);
  CHECK(CompactAttachmentHeight(logical_height, clear_height, logical_height) == logical_height);

  // Nonzero scissor, full-height fallback, and a partial wrapped EDRAM row.
  CHECK(AttachmentDrawHeight(128, 513, logical_height) == 641);
  CHECK(AttachmentDrawHeight(0, 8192, logical_height) == logical_height);
  CHECK(CompactAttachmentOwnerHeight(545, pitch) == 560);
  CHECK(CompactAttachmentHeight(608, 600) == 608);

  // A 720-pixel tall host viewport at 2x needs 361 guest rows, including its guard.
  const u32 raster_bottom = rex::gpu::ClippedViewportHeight(0, 720, 2);
  CHECK(raster_bottom == 361);
  CHECK(rex::gpu::ClippedViewportHeight(255, 466, 2) == 362);
  CHECK(rex::gpu::ClippedViewportHeight(20, 1079, 3) == 368);
  CHECK(rex::gpu::ClippedViewportHeight(UINT32_MAX, UINT32_MAX, 1) == UINT32_MAX);
  const u32 intersected_scissor = AttachmentDrawHeight(0, 8192, raster_bottom);
  CHECK(intersected_scissor == 361);
  CHECK(AttachmentDrawHeight(12, 345, raster_bottom) == 357);
  // The attachment must still cover the complete destination EDRAM ownership range.
  const u32 owner_height = CompactAttachmentOwnerHeight(75, 3);
  CHECK(owner_height == 400);
  CHECK(CompactAttachmentHeight(8192, std::max(intersected_scissor, owner_height)) == 512);
}
