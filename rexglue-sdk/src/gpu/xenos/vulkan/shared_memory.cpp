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

#include <algorithm>
#include <rex/diagnostics/compile_trace.h>
#include <utility>
#include <vector>

#include <rex/assert.h>
#include "gpu/xenos/vulkan/command_processor.h"
#include "gpu/xenos/vulkan/deferred_command_buffer.h"
#include "gpu/xenos/vulkan/shared_memory.h"
#if REX_PLATFORM_ANDROID
#include "gpu/xenos/pipeline/shader/native_multimesh_vertex_layout.h"
#endif
#include "gpu/xenos/physical_memory.h"
#include <rex/logging/log_category.h>
#include <rex/math.h>
#include <rex/bit.h>
#include "gpu/xenos/host/vulkan/vulkan_objects.h"

namespace rex::gpu::vulkan {

VulkanSharedMemory::VulkanSharedMemory(VulkanCommandProcessor& command_processor,
                                       IPhysicalMemory& memory, IPhysicalWriteWatch& watch,
                                       VkPipelineStageFlags guest_shader_pipeline_stages)
    : SharedMemory(memory, watch),
      command_processor_(command_processor),
      guest_shader_pipeline_stages_(guest_shader_pipeline_stages) {}

VulkanSharedMemory::~VulkanSharedMemory() {
  Shutdown(true);
}

bool VulkanSharedMemory::Initialize() {
#if REX_PLATFORM_ANDROID
  InitializeCommon(command_processor_.GetVulkanSettings().shared_memory_fine_cpu_write_watches.Get());
#else
  InitializeCommon();
#endif

  const gpu::vulkan::VulkanDevice* const vulkan_device = command_processor_.GetVulkanDevice();
  const gpu::vulkan::VulkanDevice::Functions& dfn = vulkan_device->GetFunctions();
  const VkDevice device = vulkan_device->GetDevice();

  const VkBufferCreateFlags sparse_flags =
      VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;
  constexpr VkBufferUsageFlags ordinary_usage =
      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

  bool native_vertex_input_supported = false;
#if REX_PLATFORM_ANDROID
  const bool native_vertex_input_requested =
      command_processor_.GetVulkanSettings().android_native_multimesh.Get() &&
      command_processor_.GetVulkanSettings().android_native_multimesh_vertex_input.Get();
  if (native_vertex_input_requested) {
    const auto& ifn = vulkan_device->GetVulkanInstance()->GetFunctions();
    const VkPhysicalDevice physical_device = vulkan_device->GetPhysicalDevice();
    VkPhysicalDeviceProperties properties;
    ifn.vkGetPhysicalDeviceProperties(physical_device, &properties);
    const auto& limits = properties.limits;
    native_vertex_input_supported =
        limits.maxVertexInputBindings > kNativeMultimeshVertexBinding &&
        limits.maxVertexInputAttributes > kNativeMultimeshVertexSecondLocation &&
        limits.maxVertexInputBindingStride >= kNativeMultimeshVertexStride &&
        limits.maxVertexInputAttributeOffset >= kNativeMultimeshVertexSecondDword * sizeof(u32);
    constexpr VkFormat native_vertex_formats[] = {VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT,
                                                  VK_FORMAT_R32G32B32_UINT,
                                                  VK_FORMAT_R32G32B32A32_UINT};
    for (VkFormat format : native_vertex_formats) {
      VkFormatProperties format_properties;
      ifn.vkGetPhysicalDeviceFormatProperties(physical_device, format, &format_properties);
      native_vertex_input_supported &=
          (format_properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
    }
  }
#endif

  VkBufferCreateInfo buffer_create_info;
  buffer_create_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buffer_create_info.pNext = nullptr;
  buffer_create_info.flags = sparse_flags;
  buffer_create_info.size = kBufferSize;
  buffer_create_info.usage = ordinary_usage;
  buffer_create_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  buffer_create_info.queueFamilyIndexCount = 0;
  buffer_create_info.pQueueFamilyIndices = nullptr;

  // Try optional vertex input within each backing route, then retry that same route
  // with ordinary usage before considering a different backing. Only a successfully
  // created/bound buffer with vertex usage admits the optional draw variant.
  auto try_backing = [&](const char* backing, auto&& create) {
    if (native_vertex_input_supported) {
      buffer_create_info.usage = ordinary_usage | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
      if (create()) {
        supports_native_multimesh_vertex_input_ = true;
        return true;
      }
      REXGPU_WARN("Shared memory: native multimesh vertex input unavailable for {} backing; "
                  "retrying ordinary usage", backing);
    }
    buffer_create_info.usage = ordinary_usage;
    return create();
  };

  if (command_processor_.GetVulkanSettings().sparse_shared_memory.Get() &&
      vulkan_device->GetProperties().sparseResidencyBuffer) {
    try_backing("sparse", [&] {
      VkBuffer buffer;
      if (dfn.vkCreateBuffer(device, &buffer_create_info, nullptr, &buffer) != VK_SUCCESS) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR("Shared memory: Failed to create the {} MB Vulkan sparse buffer",
                       kBufferSize >> 20);
        }
        return false;
      }
      VkMemoryRequirements buffer_memory_requirements;
      dfn.vkGetBufferMemoryRequirements(device, buffer, &buffer_memory_requirements);
      u32 memory_type;
      if (!rex::bit_scan_forward(buffer_memory_requirements.memoryTypeBits &
                                     vulkan_device->GetMemoryTypes().device_local,
                                 &memory_type)) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR(
              "Shared memory: Failed to get a device-local Vulkan memory type "
              "for the sparse buffer");
        }
        dfn.vkDestroyBuffer(device, buffer, nullptr);
        return false;
      }
      u32 allocation_size_log2;
      rex::bit_scan_forward(
          std::max(static_cast<u64>(buffer_memory_requirements.alignment), static_cast<u64>(1)),
          &allocation_size_log2);
      if (allocation_size_log2 >= kBufferSizeLog2) {
        dfn.vkDestroyBuffer(device, buffer, nullptr);
        return false;
      }
      // Windows drivers cap allocations at 4096 in total, so use at most 1024 here.
      InitializeSparseHostGPUMemory(
          std::max(allocation_size_log2, std::max(kHostGPUMemoryOptimalSparseAllocationLog2,
                                                  kBufferSizeLog2 - static_cast<u32>(10))));
      buffer_ = buffer;
      buffer_memory_type_ = memory_type;
      return true;
    });
  }

  if (buffer_ == VK_NULL_HANDLE && command_processor_.GetVulkanSettings().host_memory_backing.Get()) {
    try_backing("host", [&] {
      VkDeviceMemory memory;
      if (!host_backing_.CreateBuffer(vulkan_device, kBufferSize, buffer_create_info.usage,
                                      buffer_, memory, &buffer_memory_type_)) {
        return false;
      }
      buffer_memory_.push_back(memory);
      return true;
    });
  }
  if (buffer_ == VK_NULL_HANDLE) {
    REXGPU_INFO(
        "Vulkan sparse binding is not used for shared memory emulation. Video "
        "memory usage may increase significantly because a full {} MB buffer "
        "will be created",
        kBufferSize >> 20);
    buffer_create_info.flags &= ~sparse_flags;
    auto create_dense = [&] {
      VkBuffer buffer;
      if (dfn.vkCreateBuffer(device, &buffer_create_info, nullptr, &buffer) != VK_SUCCESS) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR("Shared memory: Failed to create the {} MB Vulkan buffer",
                       kBufferSize >> 20);
        }
        return false;
      }
      VkMemoryRequirements buffer_memory_requirements;
      dfn.vkGetBufferMemoryRequirements(device, buffer, &buffer_memory_requirements);
      u32 memory_type;
      if (!rex::bit_scan_forward(buffer_memory_requirements.memoryTypeBits &
                                     vulkan_device->GetMemoryTypes().device_local,
                                 &memory_type)) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR(
              "Shared memory: Failed to get a device-local Vulkan memory type for "
              "the buffer");
        }
        dfn.vkDestroyBuffer(device, buffer, nullptr);
        return false;
      }
      VkMemoryAllocateInfo buffer_memory_allocate_info;
      buffer_memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      buffer_memory_allocate_info.pNext = nullptr;
      buffer_memory_allocate_info.allocationSize = buffer_memory_requirements.size;
      buffer_memory_allocate_info.memoryTypeIndex = memory_type;
      VkMemoryDedicatedAllocateInfo buffer_memory_dedicated_allocate_info;
      if (vulkan_device->GetExtensions().ext_1_1_KHR_dedicated_allocation) {
        buffer_memory_allocate_info.pNext = &buffer_memory_dedicated_allocate_info;
        buffer_memory_dedicated_allocate_info.sType =
            VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
        buffer_memory_dedicated_allocate_info.pNext = nullptr;
        buffer_memory_dedicated_allocate_info.image = VK_NULL_HANDLE;
        buffer_memory_dedicated_allocate_info.buffer = buffer;
      }
      VkDeviceMemory buffer_memory;
      if (dfn.vkAllocateMemory(device, &buffer_memory_allocate_info, nullptr, &buffer_memory) !=
          VK_SUCCESS) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR(
              "Shared memory: Failed to allocate {} MB of memory for the Vulkan "
              "buffer", kBufferSize >> 20);
        }
        dfn.vkDestroyBuffer(device, buffer, nullptr);
        return false;
      }
      if (dfn.vkBindBufferMemory(device, buffer, buffer_memory, 0) != VK_SUCCESS) {
        if (buffer_create_info.usage == ordinary_usage) {
          REXGPU_ERROR("Shared memory: Failed to bind memory to the Vulkan buffer");
        }
        dfn.vkDestroyBuffer(device, buffer, nullptr);
        dfn.vkFreeMemory(device, buffer_memory, nullptr);
        return false;
      }
      buffer_ = buffer;
      buffer_memory_type_ = memory_type;
      buffer_memory_.push_back(buffer_memory);
      return true;
    };
    if (!try_backing("dense", create_dense)) {
      Shutdown();
      return false;
    }
  }
#if REX_PLATFORM_ANDROID
  if (native_vertex_input_requested) {
    REXGPU_INFO("Vulkan Android native multimesh vertex input shared memory: capabilities={} usage={}",
                native_vertex_input_supported, supports_native_multimesh_vertex_input_);
  }
#endif

  last_usage_ = Usage::kTransferDestination;
  last_written_range_ = std::make_pair<u32, u32>(0, 0);

  upload_buffer_pool_ = std::make_unique<gpu::vulkan::VulkanUploadBufferPool>(
      vulkan_device, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      rex::RoundUpPow2(gpu::vulkan::VulkanUploadBufferPool::kDefaultPageSize,
                       static_cast<size_t>(1) << GetPageSizeLog2()));

  InitializeUploadSnapshots(command_processor_.GetVulkanSettings().shared_memory_snapshot_cache_mb.Get(),
                            REX_PLATFORM_ANDROID);
  return true;
}

void VulkanSharedMemory::Shutdown(bool from_destructor) {
  upload_buffer_pool_.reset();

  const gpu::vulkan::VulkanDevice* const vulkan_device = command_processor_.GetVulkanDevice();
  const gpu::vulkan::VulkanDevice::Functions& dfn = vulkan_device->GetFunctions();
  const VkDevice device = vulkan_device->GetDevice();

  gpu::vulkan::objects::DestroyAndNullHandle(dfn.vkDestroyBuffer, device, buffer_);
  for (VkDeviceMemory memory : buffer_memory_) {
    dfn.vkFreeMemory(device, memory, nullptr);
  }
  buffer_memory_.clear();
  host_backing_.Reset();
  supports_native_multimesh_vertex_input_ = false;

  if (!from_destructor) {
    ShutdownCommon();
  }
}

void VulkanSharedMemory::CompletedSubmissionUpdated() {
  upload_buffer_pool_->Reclaim(command_processor_.GetCompletedSubmission());
}

void VulkanSharedMemory::EndSubmission() {
  upload_buffer_pool_->FlushWrites();
  ReportUploadSnapshots("vulkan");
}

void VulkanSharedMemory::Use(Usage usage, std::pair<u32, u32> written_range) {
  written_range.first = std::min(written_range.first, kBufferSize);
  written_range.second = std::min(written_range.second, kBufferSize - written_range.first);
  REX_ASSERT(usage != Usage::kRead || !written_range.second);
  if (last_usage_ != usage || last_written_range_.second) {
    VkPipelineStageFlags src_stage_mask, dst_stage_mask;
    VkAccessFlags src_access_mask, dst_access_mask;
    GetUsageMasks(last_usage_, src_stage_mask, src_access_mask);
    GetUsageMasks(usage, dst_stage_mask, dst_access_mask);
    VkDeviceSize offset, size;
    if (last_usage_ == usage) {
      offset = static_cast<VkDeviceSize>(last_written_range_.first);
      size = static_cast<VkDeviceSize>(last_written_range_.second);
    } else {
      // A usage change covers all earlier writes.
      offset = 0;
      size = VK_WHOLE_SIZE;
      last_usage_ = usage;
    }
    command_processor_.PushBufferMemoryBarrier(
        buffer_, offset, size, src_stage_mask, dst_stage_mask, src_access_mask, dst_access_mask,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, false);
  }
  last_written_range_ = written_range;
}

bool VulkanSharedMemory::AllocateSparseHostGPUMemoryRange(u32 offset_allocations,
                                                          u32 length_allocations) {
  if (!length_allocations) {
    return true;
  }

  const gpu::vulkan::VulkanDevice* const vulkan_device = command_processor_.GetVulkanDevice();
  const gpu::vulkan::VulkanDevice::Functions& dfn = vulkan_device->GetFunctions();
  const VkDevice device = vulkan_device->GetDevice();

  VkMemoryAllocateInfo memory_allocate_info;
  memory_allocate_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  memory_allocate_info.pNext = nullptr;
  memory_allocate_info.allocationSize = length_allocations
                                        << GetHostGPUMemorySparseGranularityLog2();
  memory_allocate_info.memoryTypeIndex = buffer_memory_type_;
  VkDeviceMemory memory;
  if (dfn.vkAllocateMemory(device, &memory_allocate_info, nullptr, &memory) != VK_SUCCESS) {
    REXGPU_FAIL(false, "Shared memory failed to allocate sparse buffer memory");
  }
  buffer_memory_.push_back(memory);

  VkSparseMemoryBind bind;
  bind.resourceOffset = offset_allocations << GetHostGPUMemorySparseGranularityLog2();
  bind.size = memory_allocate_info.allocationSize;
  bind.memory = memory;
  bind.memoryOffset = 0;
  bind.flags = 0;
  VkPipelineStageFlags bind_wait_stage_mask =
      VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
      VK_PIPELINE_STAGE_TRANSFER_BIT;
  if (vulkan_device->GetProperties().tessellationShader) {
    bind_wait_stage_mask |= VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT;
  }
  command_processor_.SparseBindBuffer(buffer_, 1, &bind, bind_wait_stage_mask);

  return true;
}

bool VulkanSharedMemory::UploadRanges(const std::vector<std::pair<u32, u32>>& upload_page_ranges) {
  if (upload_page_ranges.empty()) {
    return true;
  }
  const auto& pending_ranges = upload_page_ranges;
  // The ranges are sorted, so front and back bound the barrier.
  // Independent uploads can precede a deferred read-only pass; aliases stay ordered.
  auto& commands = command_processor_.GetDeferredCommandBuffer();
  bool hoist = last_usage_ == Usage::kRead;
  for (const auto& range : pending_ranges) {
    hoist &= commands.CanHoistSharedMemoryUpload(range.first << GetPageSizeLog2(),
                                               range.second << GetPageSizeLog2());
  }
  if (!hoist) {
    Use(Usage::kTransferDestination,
        std::make_pair(pending_ranges.front().first << GetPageSizeLog2(),
                       (pending_ranges.back().first + pending_ranges.back().second -
                        pending_ranges.front().first)
                           << GetPageSizeLog2()));
    command_processor_.SubmitBarriers(
        true, VulkanCommandProcessor::RenderPassEndReason::kSharedUpload);
  }
  DeferredCommandBuffer& command_buffer = command_processor_.GetDeferredCommandBuffer();
  u64 submission_current = command_processor_.GetCurrentSubmission();
  bool successful = true;
  upload_regions_.clear();
  VkBuffer upload_buffer_previous = VK_NULL_HANDLE;
  for (auto upload_range : pending_ranges) {
    u32 upload_range_start = upload_range.first;
    u32 upload_range_length = upload_range.second;
    while (upload_range_length) {
      VkBuffer upload_buffer;
      VkDeviceSize upload_buffer_offset, upload_buffer_size;
      u8* upload_buffer_mapping = upload_buffer_pool_->RequestPartial(
          submission_current, upload_range_length << GetPageSizeLog2(),
          static_cast<size_t>(1) << GetPageSizeLog2(), upload_buffer, upload_buffer_offset,
          upload_buffer_size);
      if (upload_buffer_mapping == nullptr) {
        REXGPU_ERROR("Shared memory: Failed to get a Vulkan upload buffer");
        successful = false;
        break;
      }
      if (!StageUpload(upload_range_start << GetPageSizeLog2(),
                       static_cast<u32>(upload_buffer_size), upload_buffer_mapping)) {
        successful = false;
        break;
      }
      if (upload_buffer_previous != upload_buffer && !upload_regions_.empty()) {
        REX_ASSERT(upload_buffer_previous != VK_NULL_HANDLE);
        if (hoist) {
        commands.HoistSharedMemoryUpload(upload_buffer_previous, buffer_,
            static_cast<u32>(upload_regions_.size()), upload_regions_.data());
      } else {
        command_buffer.CmdVkCopyBuffer(upload_buffer_previous, buffer_,
            static_cast<u32>(upload_regions_.size()), upload_regions_.data());
      }
        upload_regions_.clear();
      }
      upload_buffer_previous = upload_buffer;
      VkBufferCopy& upload_region = upload_regions_.emplace_back();
      upload_region.srcOffset = upload_buffer_offset;
      upload_region.dstOffset = static_cast<VkDeviceSize>(upload_range_start) << GetPageSizeLog2();
      upload_region.size = upload_buffer_size;
      u32 upload_buffer_pages = static_cast<u32>(upload_buffer_size >> GetPageSizeLog2());
      upload_range_start += upload_buffer_pages;
      upload_range_length -= upload_buffer_pages;
    }
    if (!successful) {
      break;
    }
  }
  if (!upload_regions_.empty()) {
    REX_ASSERT(upload_buffer_previous != VK_NULL_HANDLE);
    if (hoist) {
        commands.HoistSharedMemoryUpload(upload_buffer_previous, buffer_,
            static_cast<u32>(upload_regions_.size()), upload_regions_.data());
      } else {
        command_buffer.CmdVkCopyBuffer(upload_buffer_previous, buffer_,
            static_cast<u32>(upload_regions_.size()), upload_regions_.data());
      }
    upload_regions_.clear();
  }
  return successful;
}

void VulkanSharedMemory::GetUsageMasks(Usage usage, VkPipelineStageFlags& stage_mask,
                                       VkAccessFlags& access_mask) const {
  switch (usage) {
    case Usage::kComputeWrite:
      stage_mask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
      access_mask = VK_ACCESS_SHADER_READ_BIT;
#if REX_PLATFORM_ANDROID
      if (supports_native_multimesh_vertex_input_) {
        // Compute resolves can author bytes consumed by subsequent packed vertex
        // attributes. Make those writes available to the vertex-input dependency.
        access_mask |= VK_ACCESS_SHADER_WRITE_BIT;
      }
#endif
      return;
    case Usage::kTransferDestination:
      stage_mask = VK_PIPELINE_STAGE_TRANSFER_BIT;
      access_mask = VK_ACCESS_TRANSFER_WRITE_BIT;
      return;
    default:
      break;
  }
  stage_mask = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | guest_shader_pipeline_stages_;
  access_mask = VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
#if REX_PLATFORM_ANDROID
  if (supports_native_multimesh_vertex_input_) {
    access_mask |= VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
  }
#endif
  switch (usage) {
    case Usage::kRead:
      stage_mask |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
      access_mask |= VK_ACCESS_TRANSFER_READ_BIT;
      break;
    case Usage::kGuestDrawReadWrite:
      access_mask |= VK_ACCESS_SHADER_WRITE_BIT;
      break;
    default:
      REX_UNHANDLED_CASE(usage);
  }
}

}  // namespace rex::gpu::vulkan
