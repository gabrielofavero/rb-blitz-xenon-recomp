#include "rex_test.h"
#if defined(_WIN32)
#include "temp_folder.h"
#include "gpu/xenos/host/vulkan/native_pipeline_cache_access.h"
#include <rex/gpu/native_pipeline_cache.h>
#include <rex/platform/process.h>
#include <rex/utility.h>
#include <array>
#include <vector>

REX_TEST_CASE("Native Vulkan compute cache survives file persistence and driver reload", "[gpu][native_pipeline_cache][native_vulkan]") {
  const auto enabled = rex::platform::GetEnvironmentValue("REX_RUN_NATIVE_GPU_TESTS");
  if (!enabled || *enabled != "1") SKIP("Set REX_RUN_NATIVE_GPU_TESTS=1 on a Vulkan host");
  HMODULE loader = LoadLibraryW(L"vulkan-1.dll"); REQUIRE(loader != nullptr);
  auto unload = rex::ScopeGuard([&] { FreeLibrary(loader); });
  const auto get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
  REQUIRE(get != nullptr);
  const auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance"));
  REQUIRE(create_instance != nullptr);
  VkInstanceCreateInfo instance_info = {}; instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  VkInstance instance = VK_NULL_HANDLE;
  REQUIRE(create_instance(&instance_info, nullptr, &instance) == VK_SUCCESS);
#define LOAD(name) const auto name = reinterpret_cast<PFN_##name>(get(instance, #name)); REQUIRE(name != nullptr)
  LOAD(vkDestroyInstance);
  auto close_instance = rex::ScopeGuard([&] { vkDestroyInstance(instance, nullptr); });
  LOAD(vkEnumeratePhysicalDevices); LOAD(vkGetPhysicalDeviceProperties);
  LOAD(vkGetPhysicalDeviceQueueFamilyProperties); LOAD(vkCreateDevice); LOAD(vkDestroyDevice);
  LOAD(vkCreatePipelineCache); LOAD(vkDestroyPipelineCache); LOAD(vkGetPipelineCacheData);
  LOAD(vkMergePipelineCaches); LOAD(vkCreateShaderModule); LOAD(vkDestroyShaderModule);
  LOAD(vkCreatePipelineLayout); LOAD(vkDestroyPipelineLayout); LOAD(vkCreateComputePipelines); LOAD(vkDestroyPipeline);
#undef LOAD
  uint32_t count = 0; REQUIRE(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS);
  REQUIRE(count > 0); std::vector<VkPhysicalDevice> physical(count);
  REQUIRE(vkEnumeratePhysicalDevices(instance, &count, physical.data()) == VK_SUCCESS);
  VkDevice device = VK_NULL_HANDLE; VkPhysicalDevice selected = VK_NULL_HANDLE;
  for (auto gpu : physical) {
    uint32_t family_count = 0; vkGetPhysicalDeviceQueueFamilyProperties(gpu, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &family_count, families.data());
    for (uint32_t family = 0; family < family_count; ++family) {
      if (!(families[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) continue;
      const float priority = 1;
      VkDeviceQueueCreateInfo queue = {}; queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queue.queueFamilyIndex = family; queue.queueCount = 1; queue.pQueuePriorities = &priority;
      VkDeviceCreateInfo info = {}; info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      info.queueCreateInfoCount = 1; info.pQueueCreateInfos = &queue;
      if (vkCreateDevice(gpu, &info, nullptr, &device) == VK_SUCCESS) { selected = gpu; break; }
    }
    if (device) break;
  }
  REQUIRE(device != VK_NULL_HANDLE);
  auto close_device = rex::ScopeGuard([&] { vkDestroyDevice(device, nullptr); });
  // Minimal SPIR-V compute entry point with no resources, generated from an empty main.
  static constexpr uint32_t code[] = {
    0x07230203,0x00010000,0,6,0, 0x00020011,1, 0x0003000e,0,1,
    0x0005000f,5,4,0x6e69616d,0, 0x00060010,4,17,1,1,1,
    0x00020013,1, 0x00030021,2,1, 0x00050036,1,4,0,2,
    0x000200f8,5, 0x000100fd, 0x00010038};
  VkShaderModuleCreateInfo shader_info = {}; shader_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  shader_info.codeSize = sizeof(code); shader_info.pCode = code;
  VkShaderModule shader = VK_NULL_HANDLE;
  REQUIRE(vkCreateShaderModule(device, &shader_info, nullptr, &shader) == VK_SUCCESS);
  auto close_shader = rex::ScopeGuard([&] { vkDestroyShaderModule(device, shader, nullptr); });
  VkPipelineLayoutCreateInfo layout_info = {}; layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  REQUIRE(vkCreatePipelineLayout(device, &layout_info, nullptr, &layout) == VK_SUCCESS);
  auto close_layout = rex::ScopeGuard([&] { vkDestroyPipelineLayout(device, layout, nullptr); });
  rex::gpu::vulkan::NativePipelineCacheAccess access;
  auto close_cache = rex::ScopeGuard([&] { access.Exclusive([&](VkPipelineCache& cache) {
    if (cache) vkDestroyPipelineCache(device, cache, nullptr); cache = VK_NULL_HANDLE;
  }); });
  VkPipelineCacheCreateInfo cache_info = {}; cache_info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  REQUIRE(access.Exclusive([&](VkPipelineCache& cache) {
    return vkCreatePipelineCache(device, &cache_info, nullptr, &cache);
  }) == VK_SUCCESS);
  VkComputePipelineCreateInfo pipeline_info = {}; pipeline_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  pipeline_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; pipeline_info.stage.module = shader;
  pipeline_info.stage.pName = "main"; pipeline_info.layout = layout;
  for (unsigned run = 0; run < 2; ++run) {
    VkPipeline pipeline = VK_NULL_HANDLE;
    REQUIRE(access.Use([&](VkPipelineCache cache) {
      return vkCreateComputePipelines(device, cache, 1, &pipeline_info, nullptr, &pipeline);
    }) == VK_SUCCESS);
    vkDestroyPipeline(device, pipeline, nullptr);
    if (run) break;
    std::vector<rex::u8> bytes;
    access.Exclusive([&](VkPipelineCache& cache) {
      size_t size = 0; REQUIRE(vkGetPipelineCacheData(device, cache, &size, nullptr) == VK_SUCCESS);
      REQUIRE(size <= rex::gpu::NativePipelineCacheStore::kMaxEntryBytes);
      bytes.resize(size); REQUIRE(vkGetPipelineCacheData(device, cache, &size, bytes.data()) == VK_SUCCESS);
      bytes.resize(size); vkDestroyPipelineCache(device, cache, nullptr); cache = VK_NULL_HANDLE;
    });
    REQUIRE(bytes.size() >= sizeof(VkPipelineCacheHeaderVersionOne));
    rex::gpu::NativePipelineCacheIdentity identity; identity.source_build = "native-vulkan-test";
    identity.backend = rex::gpu::GraphicsPreparationBackend::kVulkan;
    VkPhysicalDeviceProperties properties; vkGetPhysicalDeviceProperties(selected, &properties);
    identity.adapter.vendor = properties.vendorID; identity.adapter.device = properties.deviceID;
    identity.adapter.driver_version = properties.driverVersion;
    std::memcpy(identity.adapter.device_uuid, properties.pipelineCacheUUID, VK_UUID_SIZE);
    rex::test::TempFolder folder("rex_native_vulkan_"); rex::gpu::NativePipelineCacheStore store;
    REQUIRE(store.Configure(folder.path, identity)); REQUIRE(store.Stage(1, bytes.data(), bytes.size()));
    REQUIRE(store.Flush() == 1); std::vector<rex::u8> loaded; REQUIRE(store.Load(1, loaded)); CHECK(bytes == loaded);
    cache_info.initialDataSize = loaded.size(); cache_info.pInitialData = loaded.data();
    REQUIRE(access.Exclusive([&](VkPipelineCache& cache) {
      REQUIRE(vkCreatePipelineCache(device, &cache_info, nullptr, &cache) == VK_SUCCESS);
      VkPipelineCache merge = VK_NULL_HANDLE;
      REQUIRE(vkCreatePipelineCache(device, &cache_info, nullptr, &merge) == VK_SUCCESS);
      const auto result = vkMergePipelineCaches(device, cache, 1, &merge);
      vkDestroyPipelineCache(device, merge, nullptr); return result;
    }) == VK_SUCCESS);
  }
}
#endif
