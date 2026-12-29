/**
 * @file        gpu/xenos/host/vulkan/vulkan_settings.h
 * @brief       Settings of the Vulkan driver
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <string>

#include <rex/platform.h>
#include <rex/setting.h>
#include <rex/types.h>

namespace rex::gpu::vulkan {

/** The Vulkan graphics driver owns one. */
class VulkanSettings : public SettingOwner {
 public:
  VulkanSettings() : SettingOwner("gpu.vulkan") {}

  REX_SETTING(i32, device, -1, "Physical device index, -1 selects automatically", Range{-1, 15},
              kStartupOnly);
  REX_SETTING(bool, resolution_scale_strict, false,
              "Reject unsupported or over-budget resolution scale instead of reducing it",
              kStartupOnly);
  REX_SETTING(bool, readback_resolve, false, "Read render to texture results on the CPU");
  REX_SETTING(bool, readback_memexport, false,
              "Read data written by memory export in shaders on the CPU");
  REX_SETTING(bool, async_skip_incomplete_frames, false,
              "When async shader compilation is enabled, skip presenting frames that used "
              "placeholder pipelines to avoid visible flashing");
  REX_SETTING(bool, submit_on_primary_buffer_end, true,
              "Submit command buffer when PM4 primary buffer ends");
  REX_SETTING(bool, host_memory_backing, true,
              "Use demand-paged host backing for large MoltenVK buffers", kRestart);
  REX_SETTING(i32, shared_memory_snapshot_cache_mb, 0,
              "Budget for exact CPU snapshots that avoid unchanged guest-memory uploads",
              Range{0, 128}, kRestart);
#if REX_PLATFORM_ANDROID
  REX_SETTING(bool, shared_memory_fine_cpu_write_watches, false,
              "Use smaller write-watch groups to keep neighboring GPU resources valid", kRestart);
  REX_SETTING(bool, android_reciprocal_transfer_pitch, false,
              "Use exact reciprocal multiplication for Vulkan ownership source addresses",
              kRestart);
  REX_SETTING(bool, android_static_pixel_registers, false,
              "Emit individual function variables for statically addressed pixel registers",
              kRestart);
  REX_SETTING(bool, android_native_multimesh, false,
              "Use native indexed instancing for proven CPU-backed multimesh draws", kRestart);
  REX_SETTING(bool, android_native_multimesh_vertex_input, false,
              "Use raw hardware vertex inputs for proven native multimesh draws", kRestart);
  REX_SETTING(bool, android_unsigned_pixel_textures, false,
              "Specialize pixel texture fetches for proven unsigned 2D bindings", kRestart);
  REX_SETTING(bool, android_unsigned_vertex_textures, false,
              "Specialize audited vertex texture fetches for proven unsigned 2D bindings", kRestart);
  REX_SETTING(bool, android_direct_shared_memory_loads, false,
              "Use native nonuniform descriptor access for split guest-memory loads",
              kRestart);
#endif
  REX_SETTING(bool, shared_memory_upload_batching, !REX_PLATFORM_ANDROID,
              "Batch independent guest-memory uploads before eligible Vulkan render passes");
  REX_SETTING(bool, texture_descriptor_cache, true,
              "Reuse identical texture/sampler descriptor sets within a submission");
  REX_SETTING(bool, dynamic_rendering, true,
              "Use VK_KHR_dynamic_rendering when the device supports it, render passes otherwise");
#if REX_PLATFORM_MAC
  REX_SETTING(bool, apple_blitz_unsigned_filter, false,
              "Use a reduced 15-tap Blitz fragment for unsigned textures on MoltenVK", kRestart);
  REX_SETTING(bool, apple_name_fragment_shaders, false,
              "Name MoltenVK guest fragment shaders by microcode and translation key", kRestart);
  REX_SETTING(bool, apple_warm_resize_transfer_pipelines, false,
              "Prepare RGBA8 and depth ownership transfers used during live resize", kRestart);
  REX_SETTING(bool, apple_static_transfer_pitch, false,
              "Specialize MoltenVK ownership transfer shaders for the source tile pitch", kRestart);
  REX_SETTING(bool, apple_time_draw_passes, false,
              "Time guest draw passes in detailed GPU captures", kRestart);
#endif
  REX_SETTING(bool, retire_unused_targets_on_resize, false,
              "Retire unused resize attachments behind submission fences", kRestart);
#if REX_PLATFORM_IOS
  REX_SETTING(bool, ios_trim_resize_targets, false,
              "Keep live Vulkan caches and retire unused attachments after a valid iOS resize", kRestart);
#endif
#if REX_PLATFORM_ANDROID
  REX_SETTING(bool, bounded_draw_render_area, false,
              "Bound ordinary host render target passes by observed draw scissors", kRestart);
  REX_SETTING(bool, omit_read_only_attachment_stores, false,
              "Omit dynamic rendering stores for attachments proven unwritten", kRestart);
#endif
  REX_SETTING(bool, bounded_transfer_render_area, false,
              "Bound render areas for EDRAM transfers and resolve clears", kRestart);
  REX_SETTING(i32, pipeline_creation_threads, -1,
              "Number of pipeline creation threads for async pipeline creation, -1 for auto",
              Range{-1, 32}, kRestart);
  REX_SETTING(bool, tessellation_wireframe, false, "Render tessellation as wireframe");
#if REX_PLATFORM_WIN32 && !REX_PLATFORM_XBOX_UWP
  REX_SETTING(bool, shared_memory_upload_batching_windows_integrated, false,
              "Allow upload batching on Windows integrated Vulkan framebuffer paths", kRestart);
  REX_SETTING(bool, resolve_direct_to_texture_windows_integrated, false,
              "Enable automatic write-through resolves on Windows integrated Vulkan framebuffer paths",
              kStartupOnly);
  REX_SETTING(bool, windows_time_draw_passes, false,
              "Time guest draw passes in detailed GPU captures", kRestart);
#endif
  REX_SETTING(bool, force_expand_point_sprites_in_vs, false,
              "Force point sprite expansion in the vertex shader, even when geometry shaders are "
              "available",
              kStartupOnly);
  REX_SETTING(bool, force_expand_rectangle_lists_in_vs, false,
              "Force rectangle list expansion in the vertex shader, even when geometry shaders "
              "are available",
              kStartupOnly);
  REX_SETTING(bool, force_convert_quad_lists_to_triangle_lists, false,
              "Force quad list conversion to triangle lists in primitive processing, even when "
              "geometry shaders are available",
              kStartupOnly);
  REX_SETTING(std::string, render_target_path, "", "Render target implementation path",
              kStartupOnly);
  REX_SETTING(bool, sparse_shared_memory, true, "Use sparse shared memory", kRestart);
  REX_SETTING(bool, cube_map_edge_filtering_off, false,
              "Sample cube maps without edge filtering across faces");
  REX_SETTING(bool, require_geometry_shader, !REX_PLATFORM_MAC && !REX_PLATFORM_ANDROID,
              "Require geometryShader support, disable to allow the fallback primitive emulation "
              "paths",
              kStartupOnly);
  REX_SETTING(bool, require_fill_mode_non_solid, !REX_PLATFORM_MAC && !REX_PLATFORM_ANDROID,
              "Require fillModeNonSolid support, disable to allow the fallback to solid fill for "
              "line and point polygon modes",
              kStartupOnly);
  REX_SETTING(bool, log_debug_messages, true, "Log Vulkan debug messages");
  REX_SETTING(bool, render_pass_clear, true, "Clear render pass during presentation");
#if REX_PLATFORM_IOS
  REX_SETTING(bool, ios_moltenvk_perf_log, false,
              "Log periodic native MoltenVK queue and compilation statistics on iOS", kRestart);
#endif
#if REX_PLATFORM_MAC
  REX_SETTING(bool, apple_share_paint_fence, false,
              "Track MoltenVK overlay resources with the paint submission fence", kRestart);
  REX_SETTING(bool, apple_reciprocal_transfer_pitch, false,
              "Use exact reciprocal multiplication for MoltenVK ownership source addresses",
              kRestart);
  REX_SETTING(std::string, apple_display_timing_capture, "",
              "Write bounded native Apple display timing to this CSV path on shutdown", kRestart);
#endif
#if REX_PLATFORM_ANDROID
  REX_SETTING(i32, gpu_timing_sample_interval, 60,
              "Sample Vulkan GPU submissions every N guest frames; 0 disables sampling",
              Range{0, 3600}, kRestart);
  REX_SETTING(bool, gpu_timing_sample_scopes, false,
              "Include detailed GPU scope timing only in sampled Vulkan frames", kRestart);
  REX_SETTING(i32, gpu_timing_sample_draw_pass, 0,
              "Attribute one ordinary draw pass per sampled frame, numbered from 1; 0 disables",
              Range{0, 256}, kRestart);
  REX_SETTING(bool, gpu_timing_sample_draw_groups, false,
              "Timestamp a bounded window of consecutive pipeline groups in the selected pass",
              kRestart);
  REX_SETTING(i32, gpu_timing_sample_draw_group_first, 1,
              "First pipeline group to timestamp; 0 rotates through the selected sampled pass",
              Range{0, 65536}, kRestart);
  REX_SETTING(bool, gpu_timing_sample_multimesh, false,
              "Log bounded multimesh state and retained CPU index prefixes in the sampled pass",
              kRestart);
  REX_SETTING(std::string, android_display_timing_capture, "",
              "Write bounded Android Vulkan surface timing to this CSV path on shutdown", kRestart);
  REX_SETTING(bool, separate_present_queue, true,
              "Use a separate Vulkan presentation queue when the graphics family has two queues",
              kStartupOnly);
#endif
  REX_SETTING(bool, allow_present_mode_immediate, true, "Allow immediate present mode (no vsync)");
  REX_SETTING(bool, allow_present_mode_mailbox, true,
              "Allow mailbox present mode (triple buffering)");
  REX_SETTING(bool, allow_present_mode_fifo_relaxed, true, "Allow FIFO relaxed present mode");
  REX_SETTING(bool, validation, false, "Enable Vulkan validation layers", kStartupOnly);
  REX_SETTING(bool, prefer_geometry_shader, true,
              "Prefer physical devices supporting geometryShader when selecting automatically",
              kStartupOnly);
  REX_SETTING(bool, prefer_fragment_stores_and_atomics, true,
              "Prefer physical devices supporting fragmentStoresAndAtomics when selecting "
              "automatically",
              kStartupOnly);
  REX_SETTING(bool, prefer_vertex_pipeline_stores_and_atomics, true,
              "Prefer physical devices supporting vertexPipelineStoresAndAtomics when selecting "
              "automatically",
              kStartupOnly);
  REX_SETTING(bool, prefer_fill_mode_non_solid, true,
              "Prefer physical devices supporting fillModeNonSolid when selecting automatically",
              kStartupOnly);
  REX_SETTING(bool, direct_rgba8_texture_load, false,
              "Load large tiled RGBA8 textures directly into a writable image", kStartupOnly);
  REX_SETTING(bool, resolve_direct_to_texture, false,
              "Update matching native textures during direct RGBA8 resolves", kStartupOnly);
  REX_SETTING(bool, defer_scaled_rgba8_resolves, false,
              "Keep compatible scaled RGBA8 resolves in native images until guest bytes are needed",
              kStartupOnly);

  bool ResolveDirectToTexture([[maybe_unused]] bool windows_integrated_framebuffer) const {
#if REX_PLATFORM_WIN32 && !REX_PLATFORM_XBOX_UWP
    if (windows_integrated_framebuffer && resolve_direct_to_texture.GetLayer() == SettingLayer::kDefault) {
      return resolve_direct_to_texture_windows_integrated.Get();
    }
#endif
    return resolve_direct_to_texture.Get();
  }
};

}  // namespace rex::gpu::vulkan
