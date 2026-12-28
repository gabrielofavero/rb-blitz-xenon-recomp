// SPDX-License-Identifier: BSD-3-Clause
#include "rex_test.h"
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <rex/diagnostics/compile_trace.h>
#include <rex/settings_registry.h>
#include <rex/xenos/packet.h>
#include "fake_driver_context.h"
#include "fake_title_context.h"
#include "gpu/xenos/null/null_xenos_graphics_driver.h"
#include "gpu/xenos/command_processor.h"
#include "test_memory.h"

namespace {

class FrameTestInterrupts final : public rex::IGuestInterrupts {
 public:
  explicit FrameTestInterrupts(rex::test::FakeTitleContext& title) : title_(title) {}

  rex::Result<void> RaiseGraphicsInterrupt(u32 source, u32 cpu) override {
    return title_.RaiseGraphicsInterrupt(source, cpu);
  }

  rex::Result<rex::ScopeGuard> StartHostThread(
      std::string_view name, rex::MoveOnlyFunction<void(std::stop_token)> fn) override {
    if (name == "GPU VSync") {
      return rex::ScopeGuard();
    }
    return title_.StartHostThread(name, std::move(fn));
  }

 private:
  rex::test::FakeTitleContext& title_;
};

}  // namespace

REX_TEST_CASE("Command processor produces frame cadence and empty-ring attribution",
              "[gpu][xenos][diagnostics]") {
  namespace trace = rex::diagnostics::compile_trace;
  rex::test::ReleaseTestMemory();
  rex::ScopeGuard release([] { rex::test::ReleaseTestMemory(); });
  // Bare CTest execution has no App to register this lazy owner first.
  (void)trace::Enabled();
  REQUIRE(REX_SETTINGS().SetText("diagnostics.shader_compile_trace", "true"));
  const auto previous_phase = trace::CurrentPhase();
  rex::ScopeGuard restore([&] {
    trace::SetPhase(previous_phase, "frame producer test complete");
    (void)REX_SETTINGS().Reset("diagnostics.shader_compile_trace");
  });
  trace::SetPhase(trace::Phase::kPaused, "frame producer test");
  auto& memory = rex::test::GetTestMemory();
  rex::test::FakeTitleContext title(memory);
  FrameTestInterrupts interrupts(title);
  rex::test::FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  // Suppress vblank counter tasks so the worker must wake on queue publication.
  REQUIRE(driver.AttachTitle(rex::TitleInfo{}, title, title, interrupts));
  const auto initial_frames = trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuFrame);
  const auto initial_idle = trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuIdle);
  const u32 block = memory.SystemHeapAlloc(0x2000, 0x1000, rex::kernel::kSystemHeapPhysical);
  REQUIRE(block);
  const u32 ring = memory.GetPhysicalAddress(block), writeback = ring + 0x1000;
  const u32 packets[] = {
    rex::xenos::BuildPacketType3(rex::xenos::PM4_XE_SWAP, 4), rex::xenos::kSwapSignature, 0, 1280, 720,
    rex::xenos::BuildPacketType3(rex::xenos::PM4_XE_SWAP, 4), rex::xenos::kSwapSignature, 0, 1280, 720,
  };
  for (u32 i = 0; i < std::size(packets); ++i)
    *memory.TranslatePhysical<be_u32*>(ring + i * 4) = packets[i];
  driver.InitializeRingBuffer(ring, 9);
  driver.EnableReadPointerWriteBack(writeback, 6);
  auto* processor = driver.GetCommandProcessor();
  REQUIRE(processor);
  const auto acknowledge = [&] {
    auto task = std::make_shared<std::promise<void>>();
    auto future = task->get_future();
    processor->CallInThread([task] { task->set_value(); });
    REQUIRE(future.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
  };
  // Attachment and ring setup queue worker tasks. A host sleep alone can finish
  // before a loaded host schedules that worker, so acknowledge its queue first.
  acknowledge();
  const auto idle_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuIdle).count ==
             initial_idle.count && std::chrono::steady_clock::now() < idle_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    // Closing a real empty-ring wait publishes its Scope. Retry until the
    // producer records the long span, rather than assuming a sleep proved idle.
    acknowledge();
  }
  const auto observed_idle = trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuIdle);
  CHECK(observed_idle.count >= initial_idle.count + 1);
  CHECK(observed_idle.max_us >= 50000);
  driver.WriteRegister(0x01C5, std::size(packets));
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (memory.TranslatePhysical<const be_u32*>(writeback)->Load(std::memory_order_acquire) !=
             std::size(packets) && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  CHECK(memory.TranslatePhysical<const be_u32*>(writeback)->Load(std::memory_order_acquire) ==
        std::size(packets));
  driver.DetachTitle();
  driver.Shutdown();
  CHECK(trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuFrame).count >=
        initial_frames.count + 1);
  CHECK(trace::ReadCounter(trace::Phase::kPaused, trace::Event::kGpuIdle).count >=
        initial_idle.count + 1);
}
