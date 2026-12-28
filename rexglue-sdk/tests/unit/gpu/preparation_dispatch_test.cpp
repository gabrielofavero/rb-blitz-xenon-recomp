// SPDX-License-Identifier: BSD-3-Clause
#include "rex_test.h"
#include <chrono>
#include <thread>
#include "fake_driver_context.h"
#include "fake_title_context.h"
#include "gpu/xenos/null/null_xenos_graphics_driver.h"
#include "gpu/xenos/command_processor.h"
#include "test_memory.h"

namespace {
struct Fixture {
  Fixture() { rex::test::ReleaseTestMemory(); }
  ~Fixture() { rex::test::ReleaseTestMemory(); }
};
}
REX_TEST_CASE_METHOD(Fixture,"Preparation dispatch rejects invalid and stopped generations", "[gpu][preparation]") {
  rex::test::FakeTitleContext title(rex::test::GetTestMemory());
  rex::test::FakeDriverContext context;
  rex::gpu::null::NullXenosGraphicsDriver driver;
  REQUIRE(driver.Initialize(context));
  REQUIRE(driver.AttachTitle(rex::TitleInfo{},title,title,title));
  auto* processor=driver.GetCommandProcessor();
  REQUIRE(processor);
  CHECK_FALSE(processor->BeginShaderStoragePreparation({},0x5841122D,1));
  CHECK_FALSE(processor->BeginShaderStoragePreparation("unused-cache",0,1));
  REQUIRE(processor->BeginShaderStoragePreparation("unused-cache",0x5841122D,1));
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
  while(processor->QueryShaderStoragePreparation().active && std::chrono::steady_clock::now()<deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  CHECK_FALSE(processor->QueryShaderStoragePreparation().active);
  CHECK(processor->QueryShaderStoragePreparation().phase==rex::gpu::GraphicsPreparationPhase::kFailed);
  processor->Shutdown();
  CHECK_FALSE(processor->BeginShaderStoragePreparation("unused-cache",0x5841122D,2));
  CHECK_FALSE(processor->WaitForShaderStoragePreparation().active);
  driver.DetachTitle();
  driver.Shutdown();
}
