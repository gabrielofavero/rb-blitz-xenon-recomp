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

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <rex/gpu/shared_memory_upload_hazards.h>

#include <rex/assert.h>
#include <rex/math.h>
#include <rex/platform.h>
#include "gpu/xenos/host/vulkan/api.h"
#include "gpu/xenos/host/deferred_stream.h"
#if REX_PLATFORM_ANDROID
#include "gpu/xenos/vulkan/transfer_render_area.h"
#include "gpu/xenos/vulkan/draw_attachment_stores.h"
#endif

namespace rex::gpu::vulkan {

class VulkanCommandProcessor;

class DeferredCommandBuffer {
 public:
  DeferredCommandBuffer(const VulkanCommandProcessor& command_processor,
                        size_t initial_size_bytes = size_t{1024} * 1024);

  void Reset();
  void Execute(VkCommandBuffer command_buffer);

#if REX_PLATFORM_ANDROID
  // Called only after the begin command of a known ordinary LOAD/STORE pass.
  void BeginBoundedDrawPass(VkExtent2D extent, VkExtent2D granularity) {
    draw_render_area_.Begin(extent, granularity);
  }
  void DisableBoundedDrawPass() { draw_render_area_.Disable(); }
  std::optional<VkRect2D> GetBoundedDrawArea() const { return draw_render_area_.Get(); }
  void BeginReadOnlyAttachmentStores(const VkRenderingInfo& info, bool omit_stores) {
    draw_attachment_stores_.Begin(info, omit_stores);
  }
  void InvalidateReadOnlyAttachmentStores() { draw_attachment_stores_.Invalidate(); }
  bool TrackingReadOnlyAttachmentStores() const { return draw_attachment_stores_.Active(); }
  DrawAttachmentStoreStats FinishReadOnlyAttachmentStores();
#endif

  // render_pass_begin->pNext must be null.
  void CmdVkBeginRenderPass(const VkRenderPassBeginInfo* render_pass_begin,
                            VkSubpassContents contents) {
    REX_ASSERT(render_pass_begin->pNext == nullptr);
    size_t arguments_size = sizeof(ArgsVkBeginRenderPass);
    u32 clear_value_count = render_pass_begin->clearValueCount;
    size_t clear_values_offset = 0;
    if (clear_value_count) {
      arguments_size = rex::RoundUpPow2(arguments_size, alignof(VkClearValue));
      clear_values_offset = arguments_size;
      arguments_size += sizeof(VkClearValue) * clear_value_count;
    }
    u8* args_ptr = reinterpret_cast<u8*>(WriteCommand(Command::kVkBeginRenderPass, arguments_size));
    auto& args = *reinterpret_cast<ArgsVkBeginRenderPass*>(args_ptr);
    args.render_pass = render_pass_begin->renderPass;
    args.framebuffer = render_pass_begin->framebuffer;
    args.render_area = render_pass_begin->renderArea;
    BeginSharedMemoryPass(&args);
    args.clear_value_count = clear_value_count;
    args.contents = contents;
    if (clear_value_count) {
      std::memcpy(args_ptr + clear_values_offset, render_pass_begin->pClearValues,
                  sizeof(VkClearValue) * clear_value_count);
    }
  }

  void CmdVkBindDescriptorSets(VkPipelineBindPoint pipeline_bind_point, VkPipelineLayout layout,
                               u32 first_set, u32 descriptor_set_count,
                               const VkDescriptorSet* descriptor_sets, u32 dynamic_offset_count,
                               const u32* dynamic_offsets) {
    size_t arguments_size =
        rex::RoundUpPow2(sizeof(ArgsVkBindDescriptorSets), alignof(VkDescriptorSet));
    size_t descriptor_sets_offset = arguments_size;
    arguments_size += sizeof(VkDescriptorSet) * descriptor_set_count;
    size_t dynamic_offsets_offset = 0;
    if (dynamic_offset_count) {
      arguments_size = rex::RoundUpPow2(arguments_size, alignof(u32));
      dynamic_offsets_offset = arguments_size;
      arguments_size += sizeof(u32) * dynamic_offset_count;
    }
    u8* args_ptr =
        reinterpret_cast<u8*>(WriteCommand(Command::kVkBindDescriptorSets, arguments_size));
    auto& args = *reinterpret_cast<ArgsVkBindDescriptorSets*>(args_ptr);
    args.pipeline_bind_point = pipeline_bind_point;
    args.layout = layout;
    args.first_set = first_set;
    args.descriptor_set_count = descriptor_set_count;
    args.dynamic_offset_count = dynamic_offset_count;
    std::memcpy(args_ptr + descriptor_sets_offset, static_cast<const void*>(descriptor_sets),
                sizeof(VkDescriptorSet) * descriptor_set_count);
    if (dynamic_offset_count) {
      std::memcpy(args_ptr + dynamic_offsets_offset, dynamic_offsets,
                  sizeof(u32) * dynamic_offset_count);
    }
  }

  void CmdVkBindIndexBuffer(VkBuffer buffer, VkDeviceSize offset, VkIndexType index_type) {
    auto& args = *reinterpret_cast<ArgsVkBindIndexBuffer*>(
        WriteCommand(Command::kVkBindIndexBuffer, sizeof(ArgsVkBindIndexBuffer)));
    args.buffer = buffer;
    args.offset = offset;
    args.index_type = index_type;
  }

  void CmdVkBindPipeline(VkPipelineBindPoint pipeline_bind_point, VkPipeline pipeline) {
    auto& args = *reinterpret_cast<ArgsVkBindPipeline*>(
        WriteCommand(Command::kVkBindPipeline, sizeof(ArgsVkBindPipeline)));
    args.pipeline_bind_point = pipeline_bind_point;
    args.pipeline = pipeline;
  }

  void CmdVkBindVertexBuffers(u32 first_binding, u32 binding_count, const VkBuffer* buffers,
                              const VkDeviceSize* offsets) {
    size_t arguments_size = rex::RoundUpPow2(sizeof(ArgsVkBindVertexBuffers), alignof(VkBuffer));
    size_t buffers_offset = arguments_size;
    arguments_size =
        rex::RoundUpPow2(arguments_size + sizeof(VkBuffer) * binding_count, alignof(VkDeviceSize));
    size_t offsets_offset = arguments_size;
    arguments_size += sizeof(VkDeviceSize) * binding_count;
    u8* args_ptr =
        reinterpret_cast<u8*>(WriteCommand(Command::kVkBindVertexBuffers, arguments_size));
    auto& args = *reinterpret_cast<ArgsVkBindVertexBuffers*>(args_ptr);
    args.first_binding = first_binding;
    args.binding_count = binding_count;
    std::memcpy(args_ptr + buffers_offset, static_cast<const void*>(buffers),
                sizeof(VkBuffer) * binding_count);
    std::memcpy(args_ptr + offsets_offset, offsets, sizeof(VkDeviceSize) * binding_count);
  }

  void CmdVkClearAttachmentsEmplace(u32 attachment_count, VkClearAttachment*& attachments_out,
                                    u32 rect_count, VkClearRect*& rects_out) {
    shared_upload_hazards_.Disable();
    size_t arguments_size =
        rex::RoundUpPow2(sizeof(ArgsVkClearAttachments), alignof(VkClearAttachment));
    size_t attachments_offset = arguments_size;
    arguments_size = rex::RoundUpPow2(arguments_size + sizeof(VkClearAttachment) * attachment_count,
                                      alignof(VkClearRect));
    size_t rects_offset = arguments_size;
    arguments_size += sizeof(VkClearRect) * rect_count;
    u8* args_ptr =
        reinterpret_cast<u8*>(WriteCommand(Command::kVkClearAttachments, arguments_size));
    auto& args = *reinterpret_cast<ArgsVkClearAttachments*>(args_ptr);
    args.attachment_count = attachment_count;
    args.rect_count = rect_count;
    attachments_out = reinterpret_cast<VkClearAttachment*>(args_ptr + attachments_offset);
    rects_out = reinterpret_cast<VkClearRect*>(args_ptr + rects_offset);
  }
  void CmdVkClearAttachments(u32 attachment_count, const VkClearAttachment* attachments,
                             u32 rect_count, const VkClearRect* rects) {
    VkClearAttachment* attachments_arg;
    VkClearRect* rects_arg;
    CmdVkClearAttachmentsEmplace(attachment_count, attachments_arg, rect_count, rects_arg);
    std::memcpy(attachments_arg, attachments, sizeof(VkClearAttachment) * attachment_count);
    std::memcpy(rects_arg, rects, sizeof(VkClearRect) * rect_count);
  }

  VkImageSubresourceRange* CmdVkClearColorImageEmplace(VkImage image, VkImageLayout image_layout,
                                                       const VkClearColorValue* color,
                                                       u32 range_count) {
    const size_t header_size =
        rex::RoundUpPow2(sizeof(ArgsVkClearColorImage), alignof(VkImageSubresourceRange));
    u8* args_ptr = reinterpret_cast<u8*>(WriteCommand(
        Command::kVkClearColorImage, header_size + sizeof(VkImageSubresourceRange) * range_count));
    auto& args = *reinterpret_cast<ArgsVkClearColorImage*>(args_ptr);
    args.image = image;
    args.image_layout = image_layout;
    args.color = *color;
    args.range_count = range_count;
    return reinterpret_cast<VkImageSubresourceRange*>(args_ptr + header_size);
  }
  void CmdVkClearColorImage(VkImage image, VkImageLayout image_layout,
                            const VkClearColorValue* color, u32 range_count,
                            const VkImageSubresourceRange* ranges) {
    std::memcpy(CmdVkClearColorImageEmplace(image, image_layout, color, range_count), ranges,
                sizeof(VkImageSubresourceRange) * range_count);
  }

  VkBufferCopy* CmdVkCopyBufferEmplace(VkBuffer src_buffer, VkBuffer dst_buffer, u32 region_count) {
    const size_t header_size = rex::RoundUpPow2(sizeof(ArgsVkCopyBuffer), alignof(VkBufferCopy));
    u8* args_ptr = reinterpret_cast<u8*>(
        WriteCommand(Command::kVkCopyBuffer, header_size + sizeof(VkBufferCopy) * region_count));
    auto& args = *reinterpret_cast<ArgsVkCopyBuffer*>(args_ptr);
    args.src_buffer = src_buffer;
    args.dst_buffer = dst_buffer;
    args.region_count = region_count;
    return reinterpret_cast<VkBufferCopy*>(args_ptr + header_size);
  }
  void CmdVkCopyBuffer(VkBuffer src_buffer, VkBuffer dst_buffer, u32 region_count,
                       const VkBufferCopy* regions) {
    std::memcpy(CmdVkCopyBufferEmplace(src_buffer, dst_buffer, region_count), regions,
                sizeof(VkBufferCopy) * region_count);
  }

  void CmdVkBeginQuery(VkQueryPool query_pool, u32 query, VkQueryControlFlags flags) {
    auto& args = *reinterpret_cast<ArgsVkBeginQuery*>(
        WriteCommand(Command::kVkBeginQuery, sizeof(ArgsVkBeginQuery)));
    args.query_pool = query_pool;
    args.query = query;
    args.flags = flags;
  }

  VkBufferImageCopy* CmdVkCopyBufferToImageEmplace(VkBuffer src_buffer, VkImage dst_image,
                                                   VkImageLayout dst_image_layout,
                                                   u32 region_count) {
    const size_t header_size =
        rex::RoundUpPow2(sizeof(ArgsVkCopyBufferToImage), alignof(VkBufferImageCopy));
    u8* args_ptr = reinterpret_cast<u8*>(WriteCommand(
        Command::kVkCopyBufferToImage, header_size + sizeof(VkBufferImageCopy) * region_count));
    auto& args = *reinterpret_cast<ArgsVkCopyBufferToImage*>(args_ptr);
    args.src_buffer = src_buffer;
    args.dst_image = dst_image;
    args.dst_image_layout = dst_image_layout;
    args.region_count = region_count;
    return reinterpret_cast<VkBufferImageCopy*>(args_ptr + header_size);
  }
  void CmdVkCopyBufferToImage(VkBuffer src_buffer, VkImage dst_image,
                              VkImageLayout dst_image_layout, u32 region_count,
                              const VkBufferImageCopy* regions) {
    std::memcpy(
        CmdVkCopyBufferToImageEmplace(src_buffer, dst_image, dst_image_layout, region_count),
        regions, sizeof(VkBufferImageCopy) * region_count);
  }

  void CmdVkCopyImage(VkImage source, VkImageLayout source_layout, VkImage destination,
                      VkImageLayout destination_layout, const VkImageCopy& region) {
    auto& args = *reinterpret_cast<ArgsVkCopyImage*>(
        WriteCommand(Command::kVkCopyImage, sizeof(ArgsVkCopyImage)));
    args = {source, destination, source_layout, destination_layout, region};
  }

  void CmdVkCopyQueryPoolResults(VkQueryPool query_pool, u32 first_query, u32 query_count,
                                 VkBuffer dst_buffer, VkDeviceSize dst_offset, VkDeviceSize stride,
                                 VkQueryResultFlags flags) {
    auto& args = *reinterpret_cast<ArgsVkCopyQueryPoolResults*>(
        WriteCommand(Command::kVkCopyQueryPoolResults, sizeof(ArgsVkCopyQueryPoolResults)));
    args.query_pool = query_pool;
    args.first_query = first_query;
    args.query_count = query_count;
    args.dst_buffer = dst_buffer;
    args.dst_offset = dst_offset;
    args.stride = stride;
    args.flags = flags;
  }

  void CmdVkDispatch(u32 group_count_x, u32 group_count_y, u32 group_count_z) {
    auto& args = *reinterpret_cast<ArgsVkDispatch*>(
        WriteCommand(Command::kVkDispatch, sizeof(ArgsVkDispatch)));
    args.group_count_x = group_count_x;
    args.group_count_y = group_count_y;
    args.group_count_z = group_count_z;
  }

  void CmdVkDraw(u32 vertex_count, u32 instance_count, u32 first_vertex, u32 first_instance,
                 [[maybe_unused]] const VkRect2D* guest_draw_scissor = nullptr,
                 [[maybe_unused]] u32 guest_attachment_writes = UINT32_MAX) {
#if REX_PLATFORM_ANDROID
    draw_render_area_.Include(guest_draw_scissor);
    draw_attachment_stores_.IncludeWrites(guest_attachment_writes);
#endif
    shared_upload_hazards_.FinishDraw();
    auto& args = *reinterpret_cast<ArgsVkDraw*>(WriteCommand(Command::kVkDraw, sizeof(ArgsVkDraw)));
    args.vertex_count = vertex_count;
    args.instance_count = instance_count;
    args.first_vertex = first_vertex;
    args.first_instance = first_instance;
  }

  void CmdVkDrawIndexed(u32 index_count, u32 instance_count, u32 first_index, i32 vertex_offset,
                        u32 first_instance,
                        [[maybe_unused]] const VkRect2D* guest_draw_scissor = nullptr,
                        [[maybe_unused]] u32 guest_attachment_writes = UINT32_MAX) {
#if REX_PLATFORM_ANDROID
    draw_render_area_.Include(guest_draw_scissor);
    draw_attachment_stores_.IncludeWrites(guest_attachment_writes);
#endif
    shared_upload_hazards_.FinishDraw();
    auto& args = *reinterpret_cast<ArgsVkDrawIndexed*>(
        WriteCommand(Command::kVkDrawIndexed, sizeof(ArgsVkDrawIndexed)));
    args.index_count = index_count;
    args.instance_count = instance_count;
    args.first_index = first_index;
    args.vertex_offset = vertex_offset;
    args.first_instance = first_instance;
  }

  void CmdVkEndQuery(VkQueryPool query_pool, u32 query) {
    auto& args = *reinterpret_cast<ArgsVkEndQuery*>(
        WriteCommand(Command::kVkEndQuery, sizeof(ArgsVkEndQuery)));
    args.query_pool = query_pool;
    args.query = query;
  }

  void CmdVkEndRenderPass() {
#if REX_PLATFORM_ANDROID
    FinishBoundedDrawPass(false);
#endif
    shared_pass_offset_ = SIZE_MAX;
    WriteCommand(Command::kVkEndRenderPass, 0);
  }

  // Requires VK_KHR_dynamic_rendering or Vulkan 1.3.
  void CmdVkBeginRendering(const VkRenderingInfo* rendering_info);
  void CmdVkEndRendering() {
#if REX_PLATFORM_ANDROID
    FinishBoundedDrawPass(true);
#endif
    shared_pass_offset_ = SIZE_MAX;
    WriteCommand(Command::kVkEndRendering, 0);
  }

  void CmdVkResetQueryPool(VkQueryPool query_pool, u32 first_query, u32 query_count) {
    auto& args = *reinterpret_cast<ArgsVkResetQueryPool*>(
        WriteCommand(Command::kVkResetQueryPool, sizeof(ArgsVkResetQueryPool)));
    args.query_pool = query_pool;
    args.first_query = first_query;
    args.query_count = query_count;
  }

  void CmdVkWriteTimestamp(VkQueryPool query_pool, u32 query) {
    auto& args = *reinterpret_cast<ArgsVkWriteTimestamp*>(
        WriteCommand(Command::kVkWriteTimestamp, sizeof(ArgsVkWriteTimestamp)));
    args.query_pool = query_pool;
    args.query = query;
  }

  // pNext of all barriers must be null.
  void CmdVkPipelineBarrier(VkPipelineStageFlags src_stage_mask,
                            VkPipelineStageFlags dst_stage_mask, VkDependencyFlags dependency_flags,
                            u32 memory_barrier_count, const VkMemoryBarrier* memory_barriers,
                            u32 buffer_memory_barrier_count,
                            const VkBufferMemoryBarrier* buffer_memory_barriers,
                            u32 image_memory_barrier_count,
                            const VkImageMemoryBarrier* image_memory_barriers);

  void CmdVkPushConstants(VkPipelineLayout layout, VkShaderStageFlags stage_flags, u32 offset,
                          u32 size, const void* values) {
    u8* args_ptr = reinterpret_cast<u8*>(
        WriteCommand(Command::kVkPushConstants, sizeof(ArgsVkPushConstants) + size));
    auto& args = *reinterpret_cast<ArgsVkPushConstants*>(args_ptr);
    args.layout = layout;
    args.stage_flags = stage_flags;
    args.offset = offset;
    args.size = size;
    std::memcpy(args_ptr + sizeof(ArgsVkPushConstants), values, size);
  }

  void CmdVkSetBlendConstants(const f32* blend_constants) {
    auto& args = *reinterpret_cast<ArgsVkSetBlendConstants*>(
        WriteCommand(Command::kVkSetBlendConstants, sizeof(ArgsVkSetBlendConstants)));
    std::memcpy(args.blend_constants, blend_constants, sizeof(f32) * 4);
  }

  void CmdVkSetDepthBias(f32 depth_bias_constant_factor, f32 depth_bias_clamp,
                         f32 depth_bias_slope_factor) {
    auto& args = *reinterpret_cast<ArgsVkSetDepthBias*>(
        WriteCommand(Command::kVkSetDepthBias, sizeof(ArgsVkSetDepthBias)));
    args.depth_bias_constant_factor = depth_bias_constant_factor;
    args.depth_bias_clamp = depth_bias_clamp;
    args.depth_bias_slope_factor = depth_bias_slope_factor;
  }

  void CmdVkSetScissor(u32 first_scissor, u32 scissor_count, const VkRect2D* scissors) {
    const size_t header_size = rex::RoundUpPow2(sizeof(ArgsVkSetScissor), alignof(VkRect2D));
    u8* args_ptr = reinterpret_cast<u8*>(
        WriteCommand(Command::kVkSetScissor, header_size + sizeof(VkRect2D) * scissor_count));
    auto& args = *reinterpret_cast<ArgsVkSetScissor*>(args_ptr);
    args.first_scissor = first_scissor;
    args.scissor_count = scissor_count;
    std::memcpy(args_ptr + header_size, scissors, sizeof(VkRect2D) * scissor_count);
  }

  void CmdVkSetStencilCompareMask(VkStencilFaceFlags face_mask, u32 compare_mask) {
    auto& args = *reinterpret_cast<ArgsVkSetStencilMaskReference*>(
        WriteCommand(Command::kVkSetStencilCompareMask, sizeof(ArgsVkSetStencilMaskReference)));
    args.face_mask = face_mask;
    args.mask_reference = compare_mask;
  }

  void CmdVkSetStencilReference(VkStencilFaceFlags face_mask, u32 reference) {
    auto& args = *reinterpret_cast<ArgsVkSetStencilMaskReference*>(
        WriteCommand(Command::kVkSetStencilReference, sizeof(ArgsVkSetStencilMaskReference)));
    args.face_mask = face_mask;
    args.mask_reference = reference;
  }

  void CmdVkSetStencilWriteMask(VkStencilFaceFlags face_mask, u32 write_mask) {
    auto& args = *reinterpret_cast<ArgsVkSetStencilMaskReference*>(
        WriteCommand(Command::kVkSetStencilWriteMask, sizeof(ArgsVkSetStencilMaskReference)));
    args.face_mask = face_mask;
    args.mask_reference = write_mask;
  }

  void CmdVkSetViewport(u32 first_viewport, u32 viewport_count, const VkViewport* viewports) {
    const size_t header_size = rex::RoundUpPow2(sizeof(ArgsVkSetViewport), alignof(VkViewport));
    u8* args_ptr = reinterpret_cast<u8*>(
        WriteCommand(Command::kVkSetViewport, header_size + sizeof(VkViewport) * viewport_count));
    auto& args = *reinterpret_cast<ArgsVkSetViewport*>(args_ptr);
    args.first_viewport = first_viewport;
    args.viewport_count = viewport_count;
    std::memcpy(args_ptr + header_size, viewports, sizeof(VkViewport) * viewport_count);
  }

  void SetSharedMemoryReadOnlyPass(bool read_only) {
    shared_upload_hazards_.PrepareDraw(read_only);
  }
  void MarkSharedMemoryRead(u32 start, u32 length) {
    shared_upload_hazards_.Read(start, length);
  }
  bool CanHoistSharedMemoryUpload(u32 start, u32 length) const;
  void HoistSharedMemoryUpload(VkBuffer source, VkBuffer destination, u32 count,
                              const VkBufferCopy* regions);

 private:
  enum class Command : u8 {
    kVkBeginRenderPass,
    kVkBeginQuery,
    kVkBindDescriptorSets,
    kVkBindIndexBuffer,
    kVkBindPipeline,
    kVkBindVertexBuffers,
    kVkClearAttachments,
    kVkClearColorImage,
    kVkCopyBuffer,
    kVkCopyBufferToImage,
    kVkCopyImage,
    kVkCopyQueryPoolResults,
    kVkDispatch,
    kVkDraw,
    kVkDrawIndexed,
    kVkEndQuery,
    kVkEndRenderPass,
    kVkBeginRendering,
    kVkEndRendering,
    kVkPipelineBarrier,
    kVkPushConstants,
    kVkResetQueryPool,
    kVkSetBlendConstants,
    kVkSetDepthBias,
    kVkSetScissor,
    kVkSetStencilCompareMask,
    kVkSetStencilReference,
    kVkSetStencilWriteMask,
    kVkSetViewport,
    kVkWriteTimestamp,
  };

  using Stream = gpu::DeferredStream<Command>;
  using CommandHeader = Stream::Header;
  static constexpr size_t kCommandHeaderSizeElements = Stream::kHeaderSizeElements;

  struct ArgsVkBeginRenderPass {
    VkRenderPass render_pass;
    VkFramebuffer framebuffer;
    VkRect2D render_area;
    u32 clear_value_count;
    VkSubpassContents contents;
    // Followed by aligned optional VkClearValue[].
    static_assert(alignof(VkClearValue) <= alignof(uintmax_t));
  };

  struct ArgsVkBeginRendering {
    VkRenderingFlags flags;
    VkRect2D render_area;
    u32 layer_count;
    u32 view_mask;
    u32 color_attachment_count;
    bool has_depth_attachment;
    bool has_stencil_attachment;
    // Followed by a VkRenderingAttachmentInfo per color, then depth and stencil if present.
    static_assert(alignof(VkRenderingAttachmentInfo) <= alignof(uintmax_t));
  };

  struct ArgsVkBeginQuery {
    VkQueryPool query_pool;
    u32 query;
    VkQueryControlFlags flags;
  };

  struct ArgsVkBindDescriptorSets {
    VkPipelineBindPoint pipeline_bind_point;
    VkPipelineLayout layout;
    u32 first_set;
    u32 descriptor_set_count;
    u32 dynamic_offset_count;
    // Followed by aligned VkDescriptorSet[], optional uint32_t[].
    static_assert(alignof(VkDescriptorSet) <= alignof(uintmax_t));
  };

  struct ArgsVkBindIndexBuffer {
    VkBuffer buffer;
    VkDeviceSize offset;
    VkIndexType index_type;
  };

  struct ArgsVkBindPipeline {
    VkPipelineBindPoint pipeline_bind_point;
    VkPipeline pipeline;
  };

  struct ArgsVkBindVertexBuffers {
    u32 first_binding;
    u32 binding_count;
    // Followed by aligned VkBuffer[], VkDeviceSize[].
    static_assert(alignof(VkBuffer) <= alignof(uintmax_t));
    static_assert(alignof(VkDeviceSize) <= alignof(uintmax_t));
  };

  struct ArgsVkClearAttachments {
    u32 attachment_count;
    u32 rect_count;
    // Followed by aligned VkClearAttachment[], VkClearRect[].
    static_assert(alignof(VkClearAttachment) <= alignof(uintmax_t));
    static_assert(alignof(VkClearRect) <= alignof(uintmax_t));
  };

  struct ArgsVkClearColorImage {
    VkImage image;
    VkImageLayout image_layout;
    VkClearColorValue color;
    u32 range_count;
    // Followed by aligned VkImageSubresourceRange[].
    static_assert(alignof(VkImageSubresourceRange) <= alignof(uintmax_t));
  };

  struct ArgsVkCopyBuffer {
    VkBuffer src_buffer;
    VkBuffer dst_buffer;
    u32 region_count;
    // Followed by aligned VkBufferCopy[].
    static_assert(alignof(VkBufferCopy) <= alignof(uintmax_t));
  };

  struct ArgsVkCopyBufferToImage {
    VkBuffer src_buffer;
    VkImage dst_image;
    VkImageLayout dst_image_layout;
    u32 region_count;
    // Followed by aligned VkBufferImageCopy[].
    static_assert(alignof(VkBufferImageCopy) <= alignof(uintmax_t));
  };

  struct ArgsVkCopyImage {
    VkImage source;
    VkImage destination;
    VkImageLayout source_layout;
    VkImageLayout destination_layout;
    VkImageCopy region;
  };

  struct ArgsVkCopyQueryPoolResults {
    VkQueryPool query_pool;
    u32 first_query;
    u32 query_count;
    VkBuffer dst_buffer;
    VkDeviceSize dst_offset;
    VkDeviceSize stride;
    VkQueryResultFlags flags;
  };

  struct ArgsVkDispatch {
    u32 group_count_x;
    u32 group_count_y;
    u32 group_count_z;
  };

  struct ArgsVkDraw {
    u32 vertex_count;
    u32 instance_count;
    u32 first_vertex;
    u32 first_instance;
  };

  struct ArgsVkDrawIndexed {
    u32 index_count;
    u32 instance_count;
    u32 first_index;
    i32 vertex_offset;
    u32 first_instance;
  };

  struct ArgsVkEndQuery {
    VkQueryPool query_pool;
    u32 query;
  };

  struct ArgsVkResetQueryPool {
    VkQueryPool query_pool;
    u32 first_query;
    u32 query_count;
  };

  struct ArgsVkWriteTimestamp {
    VkQueryPool query_pool;
    u32 query;
  };

  struct ArgsVkPipelineBarrier {
    VkPipelineStageFlags src_stage_mask;
    VkPipelineStageFlags dst_stage_mask;
    VkDependencyFlags dependency_flags;
    u32 memory_barrier_count;
    u32 buffer_memory_barrier_count;
    u32 image_memory_barrier_count;
    // Followed by aligned optional memory, buffer memory and image memory barrier arrays.
    static_assert(alignof(VkMemoryBarrier) <= alignof(uintmax_t));
    static_assert(alignof(VkBufferMemoryBarrier) <= alignof(uintmax_t));
    static_assert(alignof(VkImageMemoryBarrier) <= alignof(uintmax_t));
  };

  struct ArgsVkPushConstants {
    VkPipelineLayout layout;
    VkShaderStageFlags stage_flags;
    u32 offset;
    u32 size;
    // Followed by `size` bytes of values.
  };

  struct ArgsVkSetBlendConstants {
    f32 blend_constants[4];
  };

  struct ArgsVkSetDepthBias {
    f32 depth_bias_constant_factor;
    f32 depth_bias_clamp;
    f32 depth_bias_slope_factor;
  };

  struct ArgsVkSetScissor {
    u32 first_scissor;
    u32 scissor_count;
    // Followed by aligned VkRect2D[].
    static_assert(alignof(VkRect2D) <= alignof(uintmax_t));
  };

  struct ArgsVkSetStencilMaskReference {
    VkStencilFaceFlags face_mask;
    u32 mask_reference;
  };

  struct ArgsVkSetViewport {
    u32 first_viewport;
    u32 viewport_count;
    // Followed by aligned VkViewport[].
    static_assert(alignof(VkViewport) <= alignof(uintmax_t));
  };

  void BeginSharedMemoryPass(const void* arguments);
#if REX_PLATFORM_ANDROID
  void FinishBoundedDrawPass(bool dynamic_rendering);
#endif
  void ExecuteHoistedUploads(VkCommandBuffer command_buffer, size_t offset);
  void* WriteCommand(Command command, size_t arguments_size_bytes);

  const VulkanCommandProcessor& command_processor_;

  /** uintmax_t elements give uint64_t and pointer alignment to all structures. */
  Stream command_stream_;
  struct HoistedUpload {
    VkBuffer source, destination;
    std::vector<VkBufferCopy> regions;
  };
  std::unordered_map<size_t, std::vector<HoistedUpload>> shared_pass_uploads_;
  SharedMemoryUploadHazards shared_upload_hazards_;
  size_t shared_pass_offset_ = SIZE_MAX;
#if REX_PLATFORM_ANDROID
  DrawRenderArea draw_render_area_;
  DrawAttachmentStores draw_attachment_stores_;
#endif
};

}  // namespace rex::gpu::vulkan
