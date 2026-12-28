// SPDX-License-Identifier: BSD-3-Clause
#include "rex_test.h"
#include <catch2/generators/catch_generators.hpp>
#include <string>
#include <chrono>
#include <rex/platform/process.h>
#include <string_view>
#include <thread>
#include <rex/app_info.h>
#include <rex/path_settings.h>
#include <rex/driver_registration.h>
#include <rex/diagnostics/compile_trace.h>
#include <rex/gpu/graphics_driver.h>
#include <rex/gpu/xenos_graphics_driver.h>
#include <rex/utility.h>
#include "base/module_group.h"
#include "base/module_registration.h"
#include "fake_driver_context.h"
#include "fake_title_context.h"
#include "gpu/xenos/command_processor.h"
#include "gpu/xenos/xenos_graphics_driver_base.h"
#include "temp_folder.h"
#include "test_memory.h"

namespace {
class AppInfo final : public rex::IAppInfo {
 public:
  const rex::AppSysRequirements& GetRequirements() const override { return needs; }
  std::string_view GetAppName() const override { return "vulkan_preparation_test"; }
  rex::AppSysRequirements needs;
};
struct Fixture {
  Fixture() { rex::test::ReleaseTestMemory(); }
  ~Fixture() { rex::test::ReleaseTestMemory(); }
};
}

REX_TEST_CASE_METHOD(Fixture,"Native graphics preparation reopens a validated nonempty cache", "[gpu][preparation_cache_native]") {
  const auto enabled=rex::platform::GetEnvironmentValue("REX_RUN_NATIVE_GPU_TESTS");
  const auto cache=rex::platform::GetEnvironmentValue("REX_NATIVE_PREPARATION_CACHE_ROOT");
  if(!enabled || *enabled!="1" || !cache)
    SKIP("Requires native GPU opt-in and a validated cache fixture root");
#if defined(REX_TEST_HAS_D3D12_PREPARATION)
  const auto* backend=GENERATE("vulkan","d3d12");
#else
  const auto* backend="vulkan";
#endif
  INFO(backend);
  const bool d3d12=std::string_view(backend)=="d3d12";
  const auto source=std::filesystem::path(*cache)/backend/"shaders/shareable";
  const auto recipe=d3d12 ? "5841122D.rtv.d3d12.xpso" : "5841122D.fbo.vk.xpso";
  const auto recipe_bytes=std::filesystem::file_size(source/recipe);
  const auto stride=d3d12 ? 72u : 68u;
  REQUIRE(recipe_bytes>12);
  REQUIRE((recipe_bytes-12)%stride==0);
  const auto required=(recipe_bytes-12)/stride;
  rex::test::FakeDriverContext context;
  AppInfo info;
  info.needs.graphics_family=rex::GraphicsFamily::kXenos;
  rex::ModuleGroup group;
  group.Serve(static_cast<rex::IDriverContext&>(context),rex::IDriverContext::kInterface);
  group.Serve(static_cast<rex::IAppInfo&>(info),rex::IAppInfo::kInterface);
  REQUIRE(group.Load("rexgpu"));
  REQUIRE(group.Load(std::string("rexgpu-xenos-")+backend));
  REQUIRE(group.Connect());
  REQUIRE(REX_SETTINGS().SetText(rex::SettingLayer::kTitle,
      std::string("gpu.")+backend+".render_target_path",d3d12 ? "rtv" : "fbo"));
  const rex::DriverRegistration* registration=nullptr;
  for(const auto* candidate:rex::test::GetRegistrations(group,rex::DriverType::kGraphics))
    if(candidate->name==backend) registration=candidate;
  REQUIRE(registration);
  rex::test::FakeTitleContext title(rex::test::GetTestMemory());
  rex::test::TempFolder folder("rex_nonempty_preparation_");
  const auto destination=folder.path/"shaders/shareable";
  std::filesystem::create_directories(destination);
  for(const auto* name:{"5841122D.xsh",recipe})
    REQUIRE(std::filesystem::copy_file(source/name,destination/name));
  auto owner=registration->create();
  REQUIRE(owner);
  auto* driver=static_cast<rex::gpu::IGraphicsDriver*>(owner.get());
  rex::ScopeGuard cleanup([&]{ driver->Shutdown(); group.Disconnect(); });
  REQUIRE(driver->Initialize(context));
  auto* xenos=driver->AsXenos();
  REQUIRE(xenos);
  REQUIRE(xenos->SetShaderStorageDeferred(true));
  REQUIRE(REX_PATHS().cache_root.SetText(rex::SettingLayer::kTitle,folder.path.string()));
  REQUIRE(driver->AttachTitle(rex::TitleInfo{},title,title,title));
  rex::u64 previous=0;
  for(rex::u64 configuration:{1u,2u}) {
    REQUIRE(xenos->BeginShaderStoragePreparation(folder.path,0x5841122D,configuration));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(3);
    while(xenos->QueryShaderStoragePreparation().active && std::chrono::steady_clock::now()<deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto progress=xenos->QueryShaderStoragePreparation();
    INFO("generation " << progress.generation << " phase " << int(progress.phase)
         << " required " << progress.entries.required << " succeeded " << progress.entries.succeeded
         << " failed " << progress.entries.failed << " missing " << progress.entries.missing);
    REQUIRE_FALSE(progress.active);
    CHECK(progress.generation>previous);
    CHECK(progress.key.configuration==configuration);
    CHECK(progress.entries.required==required);
    CHECK(progress.entries.succeeded==required);
    CHECK(progress.entries.failed==0);
    CHECK(progress.entries.missing==0);
    CHECK(progress.ready());
    if(configuration==2) CHECK(progress.entries.already_present==required);
    previous=progress.generation;
  }
  driver->DetachTitle();
}

REX_TEST_CASE_METHOD(Fixture,"Native graphics preparation reopens empty storage without claiming coverage", "[gpu][preparation_native]") {
  const auto enabled=rex::platform::GetEnvironmentValue("REX_RUN_NATIVE_GPU_TESTS");
  if(!enabled || *enabled!="1")
    SKIP("Set REX_RUN_NATIVE_GPU_TESTS=1 on a supported graphics host");
#if defined(REX_TEST_HAS_D3D12_PREPARATION)
  const auto* backend=GENERATE("vulkan","d3d12");
#else
  const auto* backend="vulkan";
#endif
  INFO(backend);
  rex::test::FakeDriverContext context;
  AppInfo info;
  info.needs.graphics_family=rex::GraphicsFamily::kXenos;
  rex::ModuleGroup group;
  group.Serve(static_cast<rex::IDriverContext&>(context),rex::IDriverContext::kInterface);
  group.Serve(static_cast<rex::IAppInfo&>(info),rex::IAppInfo::kInterface);
  REQUIRE(group.Load("rexgpu"));
  REQUIRE(group.Load(std::string("rexgpu-xenos-")+backend));
  REQUIRE(group.Connect());
  const rex::DriverRegistration* registration=nullptr;
  for(const auto* candidate:rex::test::GetRegistrations(group,rex::DriverType::kGraphics))
    if(candidate->name==backend) registration=candidate;
  REQUIRE(registration);
  rex::test::FakeTitleContext title(rex::test::GetTestMemory());
  rex::test::TempFolder folder("rex_vulkan_preparation_");
  auto owner=registration->create();
  REQUIRE(owner);
  auto* driver=static_cast<rex::gpu::IGraphicsDriver*>(owner.get());
  rex::ScopeGuard cleanup([&]{ driver->Shutdown(); group.Disconnect(); });
  REQUIRE(driver->Initialize(context));
  auto* xenos=static_cast<rex::gpu::XenosGraphicsDriverBase*>(driver->AsXenos());
  REQUIRE(xenos);
  REQUIRE(xenos->store_shaders.Set(false));
  namespace trace=rex::diagnostics::compile_trace;
  const auto trace_phase=trace::CurrentPhase();
  const auto compute_before=trace::ReadCounter(trace_phase,trace::Event::kHelperCompute).count;
  REQUIRE(REX_PATHS().cache_root.SetText(rex::SettingLayer::kTitle, folder.path.string()));
  REQUIRE(driver->AsXenos()->SetShaderStorageDeferred(true));
  REQUIRE(driver->AttachTitle(rex::TitleInfo{},title,title,title));
  CHECK_FALSE(driver->AsXenos()->SetShaderStorageDeferred(false));
  CHECK(driver->AsXenos()->QueryShaderStoragePreparation().phase ==
        rex::gpu::GraphicsPreparationPhase::kIdle);
  auto* processor=xenos->GetCommandProcessor();
  REQUIRE(processor);
  rex::u64 previous=0;
  for(rex::u64 configuration:{1u,2u}) {
    REQUIRE(driver->AsXenos()->BeginShaderStoragePreparation(folder.path,0x5841122D,configuration));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    while(processor->QueryShaderStoragePreparation().active && std::chrono::steady_clock::now()<deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto progress=driver->AsXenos()->QueryShaderStoragePreparation();
    REQUIRE_FALSE(progress.active);
    CHECK(progress.generation>previous);
    CHECK(progress.key.configuration==configuration);
    CHECK(progress.phase==rex::gpu::GraphicsPreparationPhase::kIncomplete);
    CHECK(progress.entries.required==0);
    CHECK_FALSE(progress.ready());
    CHECK(processor->WaitForShaderStoragePreparation().generation==progress.generation);
    previous=progress.generation;
  }
  if(trace::Enabled())
    CHECK(trace::ReadCounter(trace_phase,trace::Event::kHelperCompute).count>compute_before);
  driver->DetachTitle();
  REQUIRE(driver->AttachTitle(rex::TitleInfo{},title,title,title));
  CHECK(driver->AsXenos()->QueryShaderStoragePreparation().phase ==
        rex::gpu::GraphicsPreparationPhase::kIdle);
  driver->DetachTitle();
  CHECK(driver->AsXenos()->SetShaderStorageDeferred(false));
}

#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <xxhash.h>
#include "gpu/xenos/vulkan/render_target_cache.h"

REX_TEST_CASE_METHOD(Fixture, "Native Vulkan storage preserves unsupported records before a corrupt tail",
                     "[gpu][portable_recipes_native]") {
  const auto enabled = rex::platform::GetEnvironmentValue("REX_RUN_NATIVE_GPU_TESTS");
  if (!enabled || *enabled != "1") SKIP("Requires native GPU opt-in");
  const auto* backend = "vulkan";
  rex::test::FakeDriverContext context;
  AppInfo info;
  info.needs.graphics_family=rex::GraphicsFamily::kXenos;
  rex::ModuleGroup group;
  group.Serve(static_cast<rex::IDriverContext&>(context),rex::IDriverContext::kInterface);
  group.Serve(static_cast<rex::IAppInfo&>(info),rex::IAppInfo::kInterface);
  REQUIRE(group.Load("rexgpu"));
  REQUIRE(group.Load(std::string("rexgpu-xenos-")+backend));
  REQUIRE(group.Connect());
  const rex::DriverRegistration* registration=nullptr;
  for(const auto* candidate:rex::test::GetRegistrations(group,rex::DriverType::kGraphics))
    if(candidate->name==backend) registration=candidate;
  REQUIRE(registration);
  rex::test::FakeTitleContext title(rex::test::GetTestMemory());
  rex::test::TempFolder folder("rex_vulkan_preparation_");
  REQUIRE(REX_SETTINGS().SetText(rex::SettingLayer::kTitle,
                                  "gpu.vulkan.render_target_path", "fbo"));
  const auto directory = folder.path / "shaders/shareable";
  std::filesystem::create_directories(directory);
  const auto path = directory / "5841122D.fbo.vk.xpso";
  // Golden portable schema: 12-byte header, 8-byte hash and 60-byte description.
  // Triangle fan is a valid recipe that this backend cannot currently compile.
  std::vector<rex::u8> valid(80, 0);
  valid[0] = 'X'; valid[1] = 'E'; valid[2] = 'P'; valid[3] = 'S';
  valid[8] = 0x20; valid[9] = 0x26; valid[10] = 0x02; valid[11] = 0x28;
  constexpr size_t flags = 32 + sizeof(rex::gpu::vulkan::VulkanRenderTargetCache::RenderPassKey);
  static_assert(flags == 36);
  valid[20 + flags] = 5u << 2;
  const auto hash = XXH3_64bits(valid.data() + 20, 60);
  std::memcpy(valid.data() + 12, &hash, sizeof(hash));
  auto file = valid;
  file.resize(file.size() + 68 + 3, 0);  // Invalid hash record and a partial trailing record.
  {
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(file.data()), file.size());
    REQUIRE(stream.good());
  }
  auto owner = registration->create();
  REQUIRE(owner);
  auto* driver = static_cast<rex::gpu::IGraphicsDriver*>(owner.get());
  rex::ScopeGuard cleanup([&] { driver->Shutdown(); group.Disconnect(); });
  REQUIRE(driver->Initialize(context));
  auto* xenos = driver->AsXenos();
  REQUIRE(xenos);
  REQUIRE(xenos->SetShaderStorageDeferred(true));
  REQUIRE(REX_PATHS().cache_root.SetText(rex::SettingLayer::kTitle, folder.path.string()));
  REQUIRE(driver->AttachTitle(rex::TitleInfo{}, title, title, title));
  for (rex::u64 generation : {1u, 2u}) {
    REQUIRE(xenos->BeginShaderStoragePreparation(folder.path, 0x5841122D, generation));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (xenos->QueryShaderStoragePreparation().active && std::chrono::steady_clock::now() < deadline)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto progress = xenos->QueryShaderStoragePreparation();
    REQUIRE_FALSE(progress.active);
    CHECK(progress.entries.required == 0);
    CHECK_FALSE(progress.ready());
    CHECK(std::filesystem::file_size(path) == valid.size());
    std::ifstream stream(path, std::ios::binary);
    const std::vector<rex::u8> retained((std::istreambuf_iterator<char>(stream)), {});
    CHECK(retained == valid);
  }
  driver->DetachTitle();
}
