/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <rex/diagnostics/compile_trace.h>
#include <cstdint>
#include <algorithm>
#include <rex/platform.h>
#include <rex/bit.h>
#if REX_PLATFORM_MAC
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "gpu/xenos/host/vulkan/vulkan_host_memory.h"
#include <format>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/assert.h>
#include <rex/math.h>
#include "gpu/xenos/host/vulkan/vulkan_device.h"
#include "gpu/xenos/host/vulkan/vulkan_objects.h"

namespace rex {
namespace gpu {
namespace vulkan {
namespace objects {

HostMemoryBacking::~HostMemoryBacking() { Reset(); }

void HostMemoryBacking::Reset() {
#if REX_PLATFORM_MAC
  if (mapping_) munmap(mapping_, mapping_size_);
#endif
  mapping_ = nullptr;
  mapping_size_ = 0;
}

bool HostMemoryBacking::CreateBuffer(const VulkanDevice* device, VkDeviceSize size,
                                    VkBufferUsageFlags usage, VkBuffer& buffer_out,
                                    VkDeviceMemory& memory_out, u32* type_out, VkDeviceSize allocation_limit) {
#if REX_PLATFORM_MAC
  if (mapping_ || device->GetProperties().driverID != VK_DRIVER_ID_MOLTENVK ||
      !device->GetExtensions().ext_EXT_external_memory_host) return false;
  const auto* instance = device->GetVulkanInstance();
  const auto& ifn = instance->GetFunctions();
  const auto& dfn = device->GetFunctions();
  const auto get_host_properties = reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(
      ifn.vkGetDeviceProcAddr(device->GetDevice(), "vkGetMemoryHostPointerPropertiesEXT"));
  const auto get_external_properties = reinterpret_cast<PFN_vkGetPhysicalDeviceExternalBufferProperties>(
      ifn.vkGetInstanceProcAddr(instance->GetInstance(), "vkGetPhysicalDeviceExternalBufferProperties"));
  if (!get_host_properties || !get_external_properties || !ifn.vkGetPhysicalDeviceProperties2) return false;
  auto external_info = BuildStructure<VkPhysicalDeviceExternalBufferInfo>(
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO);
  external_info.usage = usage;
  external_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
  auto external_properties = BuildStructure<VkExternalBufferProperties>(
      VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES);
  get_external_properties(device->GetPhysicalDevice(), &external_info, &external_properties);
  const auto external_features = external_properties.externalMemoryProperties.externalMemoryFeatures;
  if (!(external_features & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) return false;
  if ((external_features & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) &&
      !device->GetExtensions().ext_1_1_KHR_dedicated_allocation) return false;
  auto host_properties = BuildStructure<VkPhysicalDeviceExternalMemoryHostPropertiesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT);
  auto properties = BuildStructure<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
  properties.pNext = &host_properties;
  ifn.vkGetPhysicalDeviceProperties2(device->GetPhysicalDevice(), &properties);
  VkDeviceSize alignment = std::max(VkDeviceSize(getpagesize()),
                                  host_properties.minImportedHostPointerAlignment);
  if (!host_properties.minImportedHostPointerAlignment || (alignment & (alignment - 1))) return false;

  auto external = BuildStructure<VkExternalMemoryBufferCreateInfo>(VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO);
  external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
  auto info = BuildStructure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
  info.pNext = &external;
  info.size = size;
  info.usage = usage;
  info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer buffer;
  if (dfn.vkCreateBuffer(device->GetDevice(), &info, nullptr, &buffer) != VK_SUCCESS) return false;
  VkMemoryRequirements requirements;
  dfn.vkGetBufferMemoryRequirements(device->GetDevice(), buffer, &requirements);
  const VkDeviceSize allocation_size = rex::RoundUpPow2(requirements.size, alignment);
  // Reserve extra virtual pages so imports with alignment above the host page
  // size can still be satisfied. Trim padding without touching the data pages.
  if (!allocation_size || allocation_size > SIZE_MAX - alignment || allocation_size > allocation_limit) {
    dfn.vkDestroyBuffer(device->GetDevice(), buffer, nullptr);
    return false;
  }
  const size_t reserve_size = size_t(allocation_size + alignment);
  void* reserved = mmap(nullptr, reserve_size, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (reserved == MAP_FAILED) {
    dfn.vkDestroyBuffer(device->GetDevice(), buffer, nullptr);
    return false;
  }
  const uintptr_t base = reinterpret_cast<uintptr_t>(reserved);
  const uintptr_t aligned = rex::RoundUpPow2(base, uintptr_t(alignment));
  const size_t prefix = aligned - base;
  const size_t suffix = reserve_size - prefix - size_t(allocation_size);
  if (prefix) munmap(reserved, prefix);
  if (suffix) munmap(reinterpret_cast<void*>(aligned + allocation_size), suffix);
  mapping_ = reinterpret_cast<void*>(aligned);
  mapping_size_ = size_t(allocation_size);

  auto pointer_properties = BuildStructure<VkMemoryHostPointerPropertiesEXT>(VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT);
  u32 memory_type = 0;
  if (get_host_properties(device->GetDevice(), VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT,
                          mapping_, &pointer_properties) != VK_SUCCESS ||
      !rex::bit_scan_forward(requirements.memoryTypeBits & pointer_properties.memoryTypeBits &
                                device->GetMemoryTypes().host_coherent, &memory_type)) {
    dfn.vkDestroyBuffer(device->GetDevice(), buffer, nullptr);
    Reset();
    return false;
  }
  auto import = BuildStructure<VkImportMemoryHostPointerInfoEXT>(VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT);
  import.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
  import.pHostPointer = mapping_;
  auto dedicated = BuildStructure<VkMemoryDedicatedAllocateInfo>(
      VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO);
  if (external_features & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) {
    dedicated.buffer = buffer;
    import.pNext = &dedicated;
  }
  auto allocation = BuildStructure<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
  allocation.pNext = &import;
  allocation.allocationSize = allocation_size;
  allocation.memoryTypeIndex = memory_type;
  VkDeviceMemory memory;
  if (dfn.vkAllocateMemory(device->GetDevice(), &allocation, nullptr, &memory) != VK_SUCCESS) {
    dfn.vkDestroyBuffer(device->GetDevice(), buffer, nullptr);
    Reset();
    return false;
  }
  if (dfn.vkBindBufferMemory(device->GetDevice(), buffer, memory, 0) != VK_SUCCESS) {
    dfn.vkDestroyBuffer(device->GetDevice(), buffer, nullptr);
    dfn.vkFreeMemory(device->GetDevice(), memory, nullptr);
    Reset();
    return false;
  }
  buffer_out = buffer;
  memory_out = memory;
  if (type_out) *type_out = memory_type;
  REXGPU_INFO("MoltenVK: demand-paged host backing for {} MiB buffer", allocation_size >> 20);
  return true;
#else
  (void)device; (void)size; (void)usage; (void)buffer_out; (void)memory_out; (void)type_out;
  (void)allocation_limit;
  return false;
#endif
}

void FlushMappedMemoryRange(const VulkanDevice* const vulkan_device, const VkDeviceMemory memory,
                            const u32 memory_type, const VkDeviceSize offset,
                            const VkDeviceSize memory_size, const VkDeviceSize size) {
  REX_ASSERT(!(size != VK_WHOLE_SIZE && memory_size == VK_WHOLE_SIZE));
  REX_ASSERT(memory_size == VK_WHOLE_SIZE || offset <= memory_size);
  REX_ASSERT(memory_size == VK_WHOLE_SIZE || size <= memory_size - offset);
  if (!size ||
      (vulkan_device->GetMemoryTypes().host_coherent & (static_cast<u32>(1) << memory_type))) {
    return;
  }
  VkMappedMemoryRange range;
  range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
  range.pNext = nullptr;
  range.memory = memory;
  range.offset = offset;
  range.size = size;
  const VkDeviceSize non_coherent_atom_size = vulkan_device->GetProperties().nonCoherentAtomSize;
  range.offset = offset / non_coherent_atom_size * non_coherent_atom_size;
  if (size != VK_WHOLE_SIZE) {
    range.size = std::min(rex::RoundUpNonZero(offset + size, non_coherent_atom_size), memory_size) -
                 range.offset;
  }
  vulkan_device->GetFunctions().vkFlushMappedMemoryRanges(vulkan_device->GetDevice(), 1, &range);
}

bool CreateDedicatedAllocationBuffer(const VulkanDevice* const vulkan_device,
                                     const VkDeviceSize size, const VkBufferUsageFlags usage,
                                     const MemoryPurpose memory_purpose, VkBuffer& buffer_out,
                                     VkDeviceMemory& memory_out, u32* const memory_type_out,
                                     VkDeviceSize* const memory_size_out, VkDeviceSize allocation_limit) {
  const VulkanDevice::Functions& dfn = vulkan_device->GetFunctions();
  const VkDevice device = vulkan_device->GetDevice();

  VkBufferCreateInfo buffer_create_info;
  buffer_create_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buffer_create_info.pNext = nullptr;
  buffer_create_info.flags = 0;
  buffer_create_info.size = size;
  buffer_create_info.usage = usage;
  buffer_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  buffer_create_info.queueFamilyIndexCount = 0;
  buffer_create_info.pQueueFamilyIndices = nullptr;
  VkBuffer buffer;
  if (dfn.vkCreateBuffer(device, &buffer_create_info, nullptr, &buffer) != VK_SUCCESS) {
    return false;
  }

  VkMemoryRequirements memory_requirements;
  dfn.vkGetBufferMemoryRequirements(device, buffer, &memory_requirements);
  if (memory_requirements.size > allocation_limit) {
    dfn.vkDestroyBuffer(device, buffer, nullptr);
    return false;
  }
  u32 memory_type = ChooseMemoryType(vulkan_device->GetMemoryTypes(),
                                     memory_requirements.memoryTypeBits, memory_purpose);
  if (memory_type == UINT32_MAX) {
    dfn.vkDestroyBuffer(device, buffer, nullptr);
    return false;
  }

  VkMemoryAllocateInfo memory_allocate_info;
  memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  memory_allocate_info.pNext = nullptr;
  memory_allocate_info.allocationSize = memory_requirements.size;
  memory_allocate_info.memoryTypeIndex = memory_type;
  VkMemoryDedicatedAllocateInfo memory_dedicated_allocate_info;
  if (vulkan_device->GetExtensions().ext_1_1_KHR_dedicated_allocation) {
    memory_dedicated_allocate_info.pNext = memory_allocate_info.pNext;
    memory_allocate_info.pNext = &memory_dedicated_allocate_info;
    memory_dedicated_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    memory_dedicated_allocate_info.pNext = nullptr;
    memory_dedicated_allocate_info.image = VK_NULL_HANDLE;
    memory_dedicated_allocate_info.buffer = buffer;
  }
  VkDeviceMemory memory;
  if (dfn.vkAllocateMemory(device, &memory_allocate_info, nullptr, &memory) != VK_SUCCESS) {
    dfn.vkDestroyBuffer(device, buffer, nullptr);
    return false;
  }

  if (dfn.vkBindBufferMemory(device, buffer, memory, 0) != VK_SUCCESS) {
    dfn.vkDestroyBuffer(device, buffer, nullptr);
    dfn.vkFreeMemory(device, memory, nullptr);
    return false;
  }

  buffer_out = buffer;
  memory_out = memory;
  if (memory_type_out) {
    *memory_type_out = memory_type;
  }
  if (memory_size_out) {
    *memory_size_out = memory_allocate_info.allocationSize;
  }
  return true;
}

bool CreateDedicatedAllocationImage(const VulkanDevice* const vulkan_device,
                                    const VkImageCreateInfo& create_info,
                                    const MemoryPurpose memory_purpose, VkImage& image_out,
                                    VkDeviceMemory& memory_out, u32* const memory_type_out,
                                    VkDeviceSize* const memory_size_out) {
  const VulkanDevice::Functions& dfn = vulkan_device->GetFunctions();
  const VkDevice device = vulkan_device->GetDevice();

  VkImage image;
  if (dfn.vkCreateImage(device, &create_info, nullptr, &image) != VK_SUCCESS) {
    return false;
  }

  VkMemoryRequirements memory_requirements;
  dfn.vkGetImageMemoryRequirements(device, image, &memory_requirements);
  u32 memory_type = ChooseMemoryType(vulkan_device->GetMemoryTypes(),
                                     memory_requirements.memoryTypeBits, memory_purpose);
  if (memory_type == UINT32_MAX) {
    dfn.vkDestroyImage(device, image, nullptr);
    return false;
  }

  VkMemoryAllocateInfo memory_allocate_info;
  memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  memory_allocate_info.pNext = nullptr;
  memory_allocate_info.allocationSize = memory_requirements.size;
  memory_allocate_info.memoryTypeIndex = memory_type;
  VkMemoryDedicatedAllocateInfo memory_dedicated_allocate_info;
  if (vulkan_device->GetExtensions().ext_1_1_KHR_dedicated_allocation) {
    memory_dedicated_allocate_info.pNext = memory_allocate_info.pNext;
    memory_allocate_info.pNext = &memory_dedicated_allocate_info;
    memory_dedicated_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    memory_dedicated_allocate_info.pNext = nullptr;
    memory_dedicated_allocate_info.image = image;
    memory_dedicated_allocate_info.buffer = VK_NULL_HANDLE;
  }
  VkDeviceMemory memory;
  if (dfn.vkAllocateMemory(device, &memory_allocate_info, nullptr, &memory) != VK_SUCCESS) {
    dfn.vkDestroyImage(device, image, nullptr);
    return false;
  }

  if (dfn.vkBindImageMemory(device, image, memory, 0) != VK_SUCCESS) {
    dfn.vkDestroyImage(device, image, nullptr);
    dfn.vkFreeMemory(device, memory, nullptr);
    return false;
  }

  image_out = image;
  memory_out = memory;
  if (memory_type_out) {
    *memory_type_out = memory_type;
  }
  if (memory_size_out) {
    *memory_size_out = memory_allocate_info.allocationSize;
  }
  return true;
}

VkPipeline CreateComputePipeline(const VulkanDevice* const vulkan_device,
                                 const VkPipelineLayout layout, const VkShaderModule shader,
                                 const VkSpecializationInfo* const specialization_info,
                                 const char* const entry_point, u64 trace_key) {
  VkComputePipelineCreateInfo pipeline_create_info;
  pipeline_create_info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  pipeline_create_info.pNext = nullptr;
  pipeline_create_info.flags = 0;
  pipeline_create_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipeline_create_info.stage.pNext = nullptr;
  pipeline_create_info.stage.flags = 0;
  pipeline_create_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  pipeline_create_info.stage.module = shader;
  pipeline_create_info.stage.pName = entry_point;
  pipeline_create_info.stage.pSpecializationInfo = specialization_info;
  pipeline_create_info.layout = layout;
  pipeline_create_info.basePipelineHandle = VK_NULL_HANDLE;
  pipeline_create_info.basePipelineIndex = -1;
  VkPipeline pipeline;
  if (rex::diagnostics::compile_trace::Call(rex::diagnostics::compile_trace::Event::kHelperCompute,
        "src/gpu/xenos/host/vulkan/vulkan_objects.cpp:198",
        trace_key,
        [&] {
          return vulkan_device->CreateComputePipelines(1, &pipeline_create_info, nullptr,
          &pipeline);
        }) != VK_SUCCESS) {
    return VK_NULL_HANDLE;
  }
  return pipeline;
}

VkPipeline CreateComputePipeline(const VulkanDevice* const vulkan_device, VkPipelineLayout layout,
                                 const u32* shader_code, size_t shader_code_size_bytes,
                                 const VkSpecializationInfo* specialization_info,
                                 const char* entry_point, u64 trace_key) {
  const VkShaderModule shader =
      CreateShaderModule(vulkan_device, shader_code, shader_code_size_bytes);
  if (shader == VK_NULL_HANDLE) {
    return VK_NULL_HANDLE;
  }
  const VkPipeline pipeline =
      CreateComputePipeline(vulkan_device, layout, shader, specialization_info, entry_point, trace_key);
  vulkan_device->GetFunctions().vkDestroyShaderModule(vulkan_device->GetDevice(), shader, nullptr);
  return pipeline;
}

void DumpShader(const std::filesystem::path& dir, std::string_view name,
                std::span<const u32> code) {
  if (auto written = platform::WriteHostFile(
          dir / std::format("{}.vulkan.bin", name),
          std::span<const u8>(reinterpret_cast<const u8*>(code.data()), code.size_bytes()));
      !written) {
    REXGPU_WARN("write failed: {}", written.error().GetDescription());
  }
}

}  // namespace objects
}  // namespace vulkan
}  // namespace gpu
}  // namespace rex
