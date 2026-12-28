/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <tuple>
#include <unordered_set>
#include <utility>

#include <rex/assert.h>
#include "gpu/xenos/pipeline/render_target/cache.h"
#include "gpu/xenos/pipeline/render_target/compact_height.h"
#include <rex/xenos/register.h>
#include "gpu/xenos/draw_state.h"
#include <rex/xenos/fetch.h>
#include <rex/xenos/format.h>
#include <rex/xenos/state.h>
#include <rex/logging/log_category.h>
#include <rex/bit.h>

namespace rex::gpu {

void RenderTargetCache::GetPSIColorClampsAndKeepMasks(xenos::ColorRenderTargetFormat format,
                                                      u32 write_mask, f32& clamp_rgb_low,
                                                      f32& clamp_alpha_low, f32& clamp_rgb_high,
                                                      f32& clamp_alpha_high, u32& keep_mask_low,
                                                      u32& keep_mask_high) {
  keep_mask_low = keep_mask_high = 0;
  switch (format) {
    case xenos::ColorRenderTargetFormat::k_8_8_8_8:
    case xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA: {
      clamp_rgb_low = clamp_alpha_low = 0.0f;
      clamp_rgb_high = clamp_alpha_high = 1.0f;
      for (u32 i = 0; i < 4; ++i) {
        if (!(write_mask & (1 << i))) {
          keep_mask_low |= static_cast<u32>(0xFF) << (i * 8);
        }
      }
    } break;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_AS_10_10_10_10: {
      clamp_rgb_low = clamp_alpha_low = 0.0f;
      clamp_rgb_high = clamp_alpha_high = 1.0f;
      for (u32 i = 0; i < 3; ++i) {
        if (!(write_mask & (1 << i))) {
          keep_mask_low |= static_cast<u32>(0x3FF) << (i * 10);
        }
      }
      if (!(write_mask & 0b1000)) {
        keep_mask_low |= static_cast<u32>(3) << 30;
      }
    } break;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT_AS_16_16_16_16: {
      clamp_rgb_low = clamp_alpha_low = 0.0f;
      clamp_rgb_high = 31.875f;
      clamp_alpha_high = 1.0f;
      for (u32 i = 0; i < 3; ++i) {
        if (!(write_mask & (1 << i))) {
          keep_mask_low |= static_cast<u32>(0x3FF) << (i * 10);
        }
      }
      if (!(write_mask & 0b1000)) {
        keep_mask_low |= static_cast<u32>(3) << 30;
      }
    } break;
    case xenos::ColorRenderTargetFormat::k_16_16:
    case xenos::ColorRenderTargetFormat::k_16_16_16_16:
      clamp_rgb_low = clamp_alpha_low = -32.0f;
      clamp_rgb_high = clamp_alpha_high = 32.0f;
      if (!(write_mask & 0b0001)) {
        keep_mask_low |= 0xFFFFu;
      }
      if (!(write_mask & 0b0010)) {
        keep_mask_low |= 0xFFFF0000u;
      }
      if (format == xenos::ColorRenderTargetFormat::k_16_16_16_16) {
        if (!(write_mask & 0b0100)) {
          keep_mask_high |= 0xFFFFu;
        }
        if (!(write_mask & 0b1000)) {
          keep_mask_high |= 0xFFFF0000u;
        }
      } else {
        write_mask &= 0b0011;
      }
      break;
    case xenos::ColorRenderTargetFormat::k_16_16_FLOAT:
    case xenos::ColorRenderTargetFormat::k_16_16_16_16_FLOAT:
      clamp_rgb_low = clamp_alpha_low = -65504.0f;
      clamp_rgb_high = clamp_alpha_high = 65504.0f;
      if (!(write_mask & 0b0001)) {
        keep_mask_low |= 0xFFFFu;
      }
      if (!(write_mask & 0b0010)) {
        keep_mask_low |= 0xFFFF0000u;
      }
      if (format == xenos::ColorRenderTargetFormat::k_16_16_16_16_FLOAT) {
        if (!(write_mask & 0b0100)) {
          keep_mask_high |= 0xFFFFu;
        }
        if (!(write_mask & 0b1000)) {
          keep_mask_high |= 0xFFFF0000u;
        }
      } else {
        write_mask &= 0b0011;
      }
      break;
    case xenos::ColorRenderTargetFormat::k_32_FLOAT:
      clamp_rgb_low = clamp_alpha_low = clamp_rgb_high = clamp_alpha_high = std::nanf("");
      write_mask &= 0b0001;
      if (!(write_mask & 0b0001)) {
        keep_mask_low = ~static_cast<u32>(0);
      }
      break;
    case xenos::ColorRenderTargetFormat::k_32_32_FLOAT:
      clamp_rgb_low = clamp_alpha_low = clamp_rgb_high = clamp_alpha_high = std::nanf("");
      write_mask &= 0b0011;
      if (!(write_mask & 0b0001)) {
        keep_mask_low = ~static_cast<u32>(0);
      }
      if (!(write_mask & 0b0010)) {
        keep_mask_high = ~static_cast<u32>(0);
      }
      break;
    default:
      REX_UNHANDLED_CASE(format);
      write_mask = 0;
      break;
  }
  if (!write_mask) {
    keep_mask_low = keep_mask_high = ~static_cast<u32>(0);
  }
}

u32 RenderTargetCache::Transfer::GetRangeRectangles(u32 start_tiles, u32 end_tiles, u32 base_tiles,
                                                    u32 pitch_tiles,
                                                    xenos::MSAASamples msaa_samples, bool is_64bpp,
                                                    Rectangle* rectangles_out,
                                                    const Rectangle* cutout) {
  // EDRAM wrapping uses two clamped ranges, so start_tiles == end_tiles means an empty range.
  REX_ASSERT(start_tiles < xenos::kEDRAMTileCount);
  REX_ASSERT(end_tiles <= xenos::kEDRAMTileCount);
  REX_ASSERT(start_tiles <= end_tiles);
  // If start_tiles < base_tiles, this is the tail after EDRAM addressing wrapping.
  REX_ASSERT(start_tiles >= base_tiles || end_tiles <= base_tiles);
  REX_ASSERT(pitch_tiles != 0);
  if (start_tiles == end_tiles) {
    return 0;
  }
  u32 tile_width =
      xenos::kEDRAMTileWidthSamples >>
      (static_cast<u32>(msaa_samples >= xenos::MSAASamples::k4X) + static_cast<u32>(is_64bpp));
  u32 tile_height =
      xenos::kEDRAMTileHeightSamples >> static_cast<u32>(msaa_samples >= xenos::MSAASamples::k2X);
  u32 rectangle_count = 0;
  u32 local_offset = start_tiles < base_tiles ? xenos::kEDRAMTileCount : 0;
  u32 local_start = local_offset + start_tiles - base_tiles;
  u32 local_end = local_offset + end_tiles - base_tiles;
  // Inclusive.
  u32 rows_start = local_start / pitch_tiles;
  // Exclusive.
  u32 rows_end = (local_end + (pitch_tiles - 1)) / pitch_tiles;
  u32 row_first_start = local_start - rows_start * pitch_tiles;
  u32 row_last_end = pitch_tiles - (rows_end * pitch_tiles - local_end);
  u32 rows = rows_end - rows_start;
  if (rows == 1 || row_first_start) {
    Rectangle rectangle_first;
    rectangle_first.x_pixels = row_first_start * tile_width;
    rectangle_first.y_pixels = rows_start * tile_height;
    rectangle_first.width_pixels =
        ((rows == 1 ? row_last_end : pitch_tiles) - row_first_start) * tile_width;
    rectangle_first.height_pixels = tile_height;
    rectangle_count += AddRectangle(
        rectangle_first, rectangles_out ? rectangles_out + rectangle_count : nullptr, cutout);
    if (rows == 1) {
      return rectangle_count;
    }
  }
  u32 mid_rows_start = rows_start + 1;
  u32 mid_rows = rows - 2;
  if (!row_first_start) {
    --mid_rows_start;
    ++mid_rows;
  }
  if (row_last_end == pitch_tiles) {
    ++mid_rows;
  }
  if (mid_rows) {
    Rectangle rectangle_mid;
    rectangle_mid.x_pixels = 0;
    rectangle_mid.y_pixels = mid_rows_start * tile_height;
    rectangle_mid.width_pixels = pitch_tiles * tile_width;
    rectangle_mid.height_pixels = mid_rows * tile_height;
    rectangle_count += AddRectangle(
        rectangle_mid, rectangles_out ? rectangles_out + rectangle_count : nullptr, cutout);
  }
  if (row_last_end != pitch_tiles) {
    Rectangle rectangle_last;
    rectangle_last.x_pixels = 0;
    rectangle_last.y_pixels = (rows_end - 1) * tile_height;
    rectangle_last.width_pixels = row_last_end * tile_width;
    rectangle_last.height_pixels = tile_height;
    rectangle_count += AddRectangle(
        rectangle_last, rectangles_out ? rectangles_out + rectangle_count : nullptr, cutout);
  }
  REX_ASSERT(rectangle_count <= (cutout ? kMaxRectanglesWithCutout : kMaxRectanglesWithoutCutout));
  return rectangle_count;
}

u32 RenderTargetCache::Transfer::AddRectangle(const Rectangle& rectangle, Rectangle* rectangles_out,
                                              const Rectangle* cutout) {
  u32 rectangle_right = rectangle.x_pixels + rectangle.width_pixels;
  u32 rectangle_bottom = rectangle.y_pixels + rectangle.height_pixels;
  if (!cutout || !cutout->width_pixels || !cutout->height_pixels ||
      cutout->x_pixels >= rectangle_right ||
      cutout->x_pixels + cutout->width_pixels <= rectangle.x_pixels ||
      cutout->y_pixels >= rectangle_bottom ||
      cutout->y_pixels + cutout->height_pixels <= rectangle.y_pixels) {
    if (rectangles_out) {
      rectangles_out[0] = rectangle;
    }
    return 1;
  }
  u32 rectangle_count = 0;
  u32 cutout_right = cutout->x_pixels + cutout->width_pixels;
  u32 cutout_bottom = cutout->y_pixels + cutout->height_pixels;
  if (cutout->y_pixels > rectangle.y_pixels) {
    REX_ASSERT(cutout->y_pixels < rectangle_bottom);
    if (rectangles_out) {
      Rectangle& rectangle_upper = rectangles_out[rectangle_count];
      rectangle_upper.x_pixels = rectangle.x_pixels;
      rectangle_upper.y_pixels = rectangle.y_pixels;
      rectangle_upper.width_pixels = rectangle.width_pixels;
      rectangle_upper.height_pixels = cutout->y_pixels - rectangle.y_pixels;
    }
    ++rectangle_count;
  }
  u32 middle_top = std::max(cutout->y_pixels, rectangle.y_pixels);
  u32 middle_height = std::min(cutout_bottom, rectangle_bottom) - middle_top;
  if (cutout->x_pixels > rectangle.x_pixels) {
    REX_ASSERT(cutout->x_pixels < rectangle_right);
    if (rectangles_out) {
      Rectangle& rectangle_middle_left = rectangles_out[rectangle_count];
      rectangle_middle_left.x_pixels = rectangle.x_pixels;
      rectangle_middle_left.y_pixels = middle_top;
      rectangle_middle_left.width_pixels = cutout->x_pixels - rectangle.x_pixels;
      rectangle_middle_left.height_pixels = middle_height;
    }
    ++rectangle_count;
  }
  if (cutout_right < rectangle_right) {
    REX_ASSERT(cutout_right > rectangle.x_pixels);
    if (rectangles_out) {
      Rectangle& rectangle_middle_right = rectangles_out[rectangle_count];
      rectangle_middle_right.x_pixels = cutout_right;
      rectangle_middle_right.y_pixels = middle_top;
      rectangle_middle_right.width_pixels = rectangle_right - cutout_right;
      rectangle_middle_right.height_pixels = middle_height;
    }
    ++rectangle_count;
  }
  if (cutout_bottom < rectangle_bottom) {
    REX_ASSERT(cutout_bottom > rectangle.y_pixels);
    if (rectangles_out) {
      Rectangle& rectangle_upper = rectangles_out[rectangle_count];
      rectangle_upper.x_pixels = rectangle.x_pixels;
      rectangle_upper.y_pixels = cutout_bottom;
      rectangle_upper.width_pixels = rectangle.width_pixels;
      rectangle_upper.height_pixels = rectangle_bottom - cutout_bottom;
    }
    ++rectangle_count;
  }
  REX_ASSERT(rectangle_count <= kMaxCutoutBorderRectangles);
  return rectangle_count;
}

RenderTargetCache::~RenderTargetCache() {
  ShutdownCommon();
}

void RenderTargetCache::InitializeCommon(bool uses_stencil_bit_transfers) {
  track_known_zero_stencil_ = uses_stencil_bit_transfers && GetPath() == Path::kHostRenderTargets &&
                              settings_.skip_known_zero_stencil_transfers.Get();
  REX_ASSERT(ownership_ranges_.empty());
  ownership_ranges_.emplace(std::piecewise_construct, std::forward_as_tuple(static_cast<u32>(0)),
                            std::forward_as_tuple(xenos::kEDRAMTileCount, RenderTargetKey(),
                                                  RenderTargetKey(), RenderTargetKey()));
}

void RenderTargetCache::DestroyAllRenderTargets() noexcept {
  known_zero_stencil_tiles_.reset();
  ownership_ranges_.clear();
  render_targets_.clear();
}

void RenderTargetCache::ShutdownCommon() noexcept {
  DestroyAllRenderTargets();
}

void RenderTargetCache::ClearCache() {
  known_zero_stencil_tiles_.reset();
  RemoveUnusedRenderTargets(TargetCleanup::kImmediate);
}

void RenderTargetCache::RetireUnusedRenderTargets() {
  std::ranges::fill(last_update_used_render_targets_, nullptr);
  std::ranges::fill(last_update_accumulated_render_targets_, nullptr);
  ResetAccumulatedRenderTargets();
#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
  retained_resize_frame_ = resize_tracking_frame_;
#endif
  RemoveUnusedRenderTargets(TargetCleanup::kResize);
}

#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
void RenderTargetCache::RetireResizeFrameTargets() {
  if (!retained_resize_frame_) return;
  std::ranges::fill(last_update_used_render_targets_, nullptr);
  std::ranges::fill(last_update_accumulated_render_targets_, nullptr);
  ResetAccumulatedRenderTargets();
  RemoveUnusedRenderTargets(TargetCleanup::kResizeFollowup);
  retained_resize_frame_ = 0;
}
#endif

void RenderTargetCache::RemoveUnusedRenderTargets(TargetCleanup cleanup,
                                                 [[maybe_unused]] u64 completed_submission) {
#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
  size_t frame_targets_kept = 0;
#endif
  const size_t previous_count = render_targets_.size();
  if (!render_targets_.empty()) {
    std::unordered_set<RenderTargetKey, RenderTargetKey::Hasher> used_render_targets;
    for (const auto& ownership_range_pair : ownership_ranges_) {
      const OwnershipRange& ownership_range = ownership_range_pair.second;
      if (!ownership_range.render_target.IsEmpty()) {
        used_render_targets.emplace(ownership_range.render_target);
      }
      if (!ownership_range.host_depth_render_target_unorm24.IsEmpty()) {
        used_render_targets.emplace(ownership_range.host_depth_render_target_unorm24);
      }
      if (!ownership_range.host_depth_render_target_float24.IsEmpty()) {
        used_render_targets.emplace(ownership_range.host_depth_render_target_float24);
      }
    }
    if (render_targets_.size() != used_render_targets.size()) {
      decltype(render_targets_)::iterator it_next;
      for (auto it = render_targets_.begin(); it != render_targets_.end(); it = it_next) {
        it_next = std::next(it);
        if (!it->second) {
          if (cleanup == TargetCleanup::kImmediate || cleanup == TargetCleanup::kResize) {
            render_targets_.erase(it);
          }
          continue;
        }
        if (used_render_targets.contains(it->first)) continue;
#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
        // Ownership records the last writer of each tile. A later pass can
        // take all the tiles from an attachment that the next frame still uses.
        // Keep attachments looked up in the published frame to avoid allocating
        // them again while the first copies are waiting for a submission fence.
        const bool used_in_resize_frame = retained_resize_frame_ &&
            it->second->last_resize_tracking_frame_ == retained_resize_frame_;
        if (cleanup == TargetCleanup::kResize && used_in_resize_frame) {
          ++frame_targets_kept;
          continue;
        }
        // Keep the warmed targets that later frames actually used. The
        // follow-up only retires attachments left over from the resize frame.
        if (cleanup == TargetCleanup::kResizeFollowup && !used_in_resize_frame) continue;
#endif
#if REX_PLATFORM_XBOX_UWP
        if (cleanup == TargetCleanup::kMemoryPressure &&
            it->second->last_usage_submission_ > completed_submission) {
          continue;
        }
#endif
        if (cleanup != TargetCleanup::kImmediate && cleanup != TargetCleanup::kMemoryPressure) {
          RetireRenderTarget(std::move(it->second));
        }
        render_targets_.erase(it);
      }
    }
  }
#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
  if (cleanup == TargetCleanup::kResizeFollowup) {
    REXGPU_INFO("Render target cache cleanup: retired {} targets used only by the resize frame",
                previous_count - render_targets_.size());
    return;
  }
#endif
#if REX_PLATFORM_XBOX_UWP
  if (cleanup == TargetCleanup::kMemoryPressure) {
    const size_t released = previous_count - render_targets_.size();
    if (released) {
      std::ranges::fill(last_update_used_render_targets_, nullptr);
      std::ranges::fill(last_update_accumulated_render_targets_, nullptr);
      ResetAccumulatedRenderTargets();
      for (auto& transfers : last_update_transfers_) transfers.clear();
      REXGPU_INFO("Xbox D3D12 render target reclaim: released={} safe_submission={}",
                  released, completed_submission);
    }
    return;
  }
#endif
  REXGPU_INFO("Render target cache cleanup: {} -> {} targets; owned EDRAM targets preserved",
              previous_count, render_targets_.size());
#if REX_PLATFORM_IOS || REX_PLATFORM_WIN32
  if (cleanup == TargetCleanup::kResize && retained_resize_frame_) {
    REXGPU_INFO("Render target cache cleanup: kept {} unowned attachments used in the published frame",
                frame_targets_kept);
  }
#endif
}

void RenderTargetCache::BeginFrame() {
  ResetAccumulatedRenderTargets();
}

bool RenderTargetCache::Update(bool is_rasterization_done,
                               xenos::reg::RB_DEPTHCONTROL normalized_depth_control,
                               u32 normalized_color_mask, const Shader& vertex_shader) {
  return UpdateWithRasterBounds(is_rasterization_done, normalized_depth_control,
                                normalized_color_mask, vertex_shader,
                                std::numeric_limits<u32>::max());
}

#if REX_PLATFORM_IOS
RenderTargetCache::DrawAttachmentCoverage RenderTargetCache::TakeDrawAttachmentCoverage() {
  return std::exchange(draw_attachment_coverage_, {});
}
#endif

bool RenderTargetCache::UpdateWithRasterBounds(
    bool is_rasterization_done, xenos::reg::RB_DEPTHCONTROL normalized_depth_control,
    u32 normalized_color_mask, const Shader& vertex_shader, u32 raster_height) {
  const xenos::RegisterFile& regs = GetRegisterFile();
  bool interlock_barrier_only = GetPath() == Path::kPixelShaderInterlock;

  auto rb_surface_info = regs.Get<xenos::reg::RB_SURFACE_INFO>();
  xenos::MSAASamples msaa_samples = rb_surface_info.msaa_samples;
  REX_ASSERT(msaa_samples <= xenos::MSAASamples::k4X);
  if (msaa_samples > xenos::MSAASamples::k4X) {
    REX_ASSERT_ALWAYS();
    REXGPU_FAIL(false, "{}x MSAA requested by the guest, Xenos only supports up to 4x",
                static_cast<u32>(1) << static_cast<u32>(msaa_samples));
  }
  u32 msaa_samples_x_log2 = static_cast<u32>(msaa_samples >= xenos::MSAASamples::k4X);
  u32 pitch_pixels = rb_surface_info.surface_pitch;
  REX_ASSERT(pitch_pixels || !is_rasterization_done);
  if (!pitch_pixels) {
    is_rasterization_done = false;
  } else if (pitch_pixels > xenos::kTexture2DCubeMaxWidthHeight) {
    REXGPU_FAIL(false,
                "Surface pitch {} larger than the maximum texture width {} specified "
                "by the guest",
                pitch_pixels, xenos::kTexture2DCubeMaxWidthHeight);
  }
  u32 pitch_tiles_at_32bpp =
      ((pitch_pixels << msaa_samples_x_log2) + (xenos::kEDRAMTileWidthSamples - 1)) /
      xenos::kEDRAMTileWidthSamples;
  if (!interlock_barrier_only) {
    u32 pitch_pixels_tile_aligned_scaled = pitch_tiles_at_32bpp *
                                           (xenos::kEDRAMTileWidthSamples >> msaa_samples_x_log2) *
                                           GetDrawResolutionScaleX();
    u32 max_render_target_width = GetMaxRenderTargetWidth();
    if (pitch_pixels_tile_aligned_scaled > max_render_target_width) {
      REXGPU_FAIL(false,
                  "Surface pitch aligned to EDRAM tiles and resolution scaled {} "
                  "larger than the maximum host render target width {}",
                  pitch_pixels_tile_aligned_scaled, max_render_target_width);
    }
  }

  // Index 0 is depth and stencil, 1 to 4 are color. Depth and stencil precede color.
  u32 depth_and_color_rts_used_bits = 0;
  u32 edram_bases[1 + xenos::kMaxColorRenderTargets];
  u32 resource_formats[1 + xenos::kMaxColorRenderTargets];
  u32 rts_are_64bpp = 0;
  if (is_rasterization_done) {
    if (normalized_depth_control.z_enable || normalized_depth_control.stencil_enable) {
      depth_and_color_rts_used_bits |= 1;
      auto rb_depth_info = regs.Get<xenos::reg::RB_DEPTH_INFO>();
      edram_bases[0] = rb_depth_info.depth_base;
      // With pixel shader interlock the addressing is the same regardless of the format.
      resource_formats[0] =
          interlock_barrier_only ? 0 : static_cast<u32>(rb_depth_info.depth_format);
    }
    for (u32 i = 0; i < xenos::kMaxColorRenderTargets; ++i) {
      if (!(normalized_color_mask & (static_cast<u32>(0b1111) << (4 * i)))) {
        continue;
      }
      auto color_info =
          regs.Get<xenos::reg::RB_COLOR_INFO>(xenos::reg::RB_COLOR_INFO::kRTRegisterIndices[i]);
      u32 rt_bit_index = 1 + i;
      depth_and_color_rts_used_bits |= static_cast<u32>(1) << rt_bit_index;
      edram_bases[rt_bit_index] = color_info.color_base;
      xenos::ColorRenderTargetFormat color_format =
          regs.Get<xenos::reg::RB_COLOR_INFO>(xenos::reg::RB_COLOR_INFO::kRTRegisterIndices[i])
              .color_format;
      bool is_64bpp = xenos::IsColorRenderTargetFormat64bpp(color_format);
      if (is_64bpp) {
        rts_are_64bpp |= static_cast<u32>(1) << rt_bit_index;
      }
      xenos::ColorRenderTargetFormat color_resource_format;
      if (interlock_barrier_only) {
        // Only address mapping and access overlap between draws matter, so only pixel size does.
        color_resource_format = is_64bpp ? xenos::ColorRenderTargetFormat::k_16_16_16_16
                                         : xenos::ColorRenderTargetFormat::k_8_8_8_8;
      } else {
        color_resource_format = GetColorResourceFormat(xenos::GetStorageColorFormat(color_format));
      }
      resource_formats[rt_bit_index] = static_cast<u32>(color_resource_format);
    }
  }

  u32 rts_remaining;
  u32 rt_index;

  rts_remaining = depth_and_color_rts_used_bits & ~(static_cast<u32>(1));
  while (rex::bit_scan_forward(rts_remaining, &rt_index)) {
    rts_remaining &= ~(static_cast<u32>(1) << rt_index);
    u32 edram_base = edram_bases[rt_index];
    u32 rts_other_remaining =
        depth_and_color_rts_used_bits &
        (~((static_cast<u32>(1) << (rt_index + 1)) - 1) | static_cast<u32>(1));
    u32 rt_other_index;
    while (rex::bit_scan_forward(rts_other_remaining, &rt_other_index)) {
      rts_other_remaining &= ~(static_cast<u32>(1) << rt_other_index);
      if (edram_bases[rt_other_index] == edram_base) {
        depth_and_color_rts_used_bits &= ~(static_cast<u32>(1) << rt_other_index);
      }
    }
  }

  if (!interlock_barrier_only) {
    for (auto& transfers : last_update_transfers_) {
      transfers.clear();
    }
  }

  const bool compact_single_sample =
      !interlock_barrier_only && msaa_samples == xenos::MSAASamples::k1X &&
      settings_.compact_rgba8_render_targets.Get() && SupportsCompactRenderTargets();
#if REX_PLATFORM_XBOX_UWP
  const bool compact_multisampled = !interlock_barrier_only &&
      msaa_samples != xenos::MSAASamples::k1X && SupportsCompactMultisampledTargets();
#else
  constexpr bool compact_multisampled = false;
#endif
  const bool compact_draw = compact_single_sample || compact_multisampled;
  if (!depth_and_color_rts_used_bits) {
    if (compact_draw) {
      ResetAccumulatedTargetsIfTooShort(GetRenderTargetHeight(pitch_tiles_at_32bpp, msaa_samples),
                                       compact_multisampled);
    }
    std::ranges::fill(last_update_used_render_targets_, nullptr);
    if (are_accumulated_render_targets_valid_) {
      for (const RenderTarget* render_target : last_update_accumulated_render_targets_) {
        if (!render_target) {
          continue;
        }
        RenderTargetKey rt_key = render_target->GetKey();
        if (rt_key.pitch_tiles_at_32bpp != pitch_tiles_at_32bpp ||
            rt_key.msaa_samples != msaa_samples) {
          are_accumulated_render_targets_valid_ = false;
          break;
        }
      }
    }
    if (!are_accumulated_render_targets_valid_) {
      std::ranges::fill(last_update_accumulated_render_targets_, nullptr);
    }
    return true;
  }

  const u32 logical_height = GetRenderTargetHeight(pitch_tiles_at_32bpp, msaa_samples);
  u32 required_draw_height = logical_height;
  if (compact_draw) {
    draw_state::Scissor scissor;
    draw_state::GetScissor(regs, scissor);
    required_draw_height = AttachmentDrawHeight(scissor.offset[1], scissor.extent[1],
                                               std::min(logical_height, raster_height));
    if (compact_single_sample) ResetAccumulatedTargetsIfTooShort(required_draw_height);
  }
#if REX_PLATFORM_IOS
  const bool measure_coverage = !interlock_barrier_only && is_rasterization_done &&
                                measure_draw_attachment_coverage_;
  draw_state::Scissor coverage_scissor{};
  if (measure_coverage) {
    draw_state::GetScissor(regs, coverage_scissor);
  }
#endif
  u32 height_used =
      std::min(logical_height, draw_extent_estimator_.EstimateMaxY(
                   interlock_barrier_only
                       ? settings_.execute_unclipped_draw_vs_on_cpu_for_psi_render_backend.Get()
                       : true,
                   vertex_shader));
  if (compact_multisampled) {
    // A draw cannot modify EDRAM rows outside the effective raster bounds.
    // Resolve clears compute their own ownership separately.
    height_used = std::min(height_used, required_draw_height);
  }

  std::pair<u32, u32> edram_bases_sorted[1 + xenos::kMaxColorRenderTargets];
  u32 edram_bases_sorted_count = 0;
  rts_remaining = depth_and_color_rts_used_bits;
  while (rex::bit_scan_forward(rts_remaining, &rt_index)) {
    rts_remaining &= ~(static_cast<u32>(1) << rt_index);
    edram_bases_sorted[edram_bases_sorted_count++] =
        std::make_pair(edram_bases[rt_index], rt_index);
  }
  std::sort(edram_bases_sorted, edram_bases_sorted + edram_bases_sorted_count);
  u32 rt_max_distance_tiles_at_64bpp = xenos::kEDRAMTileCount * 2;
  if (settings_.mrt_edram_used_range_clamp_to_min.Get() && edram_bases_sorted_count >= 2) {
    for (u32 i = 1; i < edram_bases_sorted_count; ++i) {
      const std::pair<u32, u32>& rt_base_prev = edram_bases_sorted[i - 1];
      rt_max_distance_tiles_at_64bpp =
          std::min(rt_max_distance_tiles_at_64bpp,
                   (edram_bases_sorted[i].first - rt_base_prev.first)
                       << (((rts_are_64bpp >> rt_base_prev.second) & 1) ^ 1));
    }
    const std::pair<u32, u32>& rt_base_last = edram_bases_sorted[edram_bases_sorted_count - 1];
    rt_max_distance_tiles_at_64bpp =
        std::min(rt_max_distance_tiles_at_64bpp,
                 (xenos::kEDRAMTileCount + edram_bases_sorted[0].first - rt_base_last.first)
                     << (((rts_are_64bpp >> rt_base_last.second) & 1) ^ 1));
  }

  RenderTargetKey rt_keys[1 + xenos::kMaxColorRenderTargets];
  RenderTarget* rts[1 + xenos::kMaxColorRenderTargets];
  u32 rt_lengths_tiles[1 + xenos::kMaxColorRenderTargets];
  u32 length_used_tiles_at_32bpp =
      ((height_used << static_cast<u32>(msaa_samples >= xenos::MSAASamples::k2X)) +
       (xenos::kEDRAMTileHeightSamples - 1)) /
      xenos::kEDRAMTileHeightSamples * pitch_tiles_at_32bpp;
  for (u32 i = 0; i < edram_bases_sorted_count; ++i) {
    const std::pair<u32, u32>& rt_base_index = edram_bases_sorted[i];
    u32 rt_base = rt_base_index.first;
    u32 rt_bit_index = rt_base_index.second;
    RenderTargetKey& rt_key = rt_keys[rt_bit_index];
    rt_key.base_tiles = rt_base;
    rt_key.pitch_tiles_at_32bpp = pitch_tiles_at_32bpp;
    rt_key.msaa_samples = msaa_samples;
    rt_key.is_depth = rt_bit_index == 0;
    rt_key.resource_format = resource_formats[rt_bit_index];
    u32 rt_is_64bpp = (rts_are_64bpp >> rt_bit_index) & 1;
    // The last target can extend to the first one's base (itself if alone), wrapping in EDRAM.
    rt_lengths_tiles[i] = std::min(std::min(length_used_tiles_at_32bpp << rt_is_64bpp,
                                            rt_max_distance_tiles_at_64bpp >> (rt_is_64bpp ^ 1)),
                                   ((i + 1 < edram_bases_sorted_count)
                                        ? edram_bases_sorted[i + 1].first
                                        : (xenos::kEDRAMTileCount + edram_bases_sorted[0].first)) -
                                       rt_base);
  }
  if (!interlock_barrier_only) {
    u32 common_msaa_height = 0;
    if (compact_multisampled) {
      // The Xbox output merger can bind matching extents without depending on
      // support for a smaller depth or color view. An existing taller target
      // or an uncompacted format sets the height for this whole draw.
      common_msaa_height = required_draw_height;
      for (u32 i = 0; i < edram_bases_sorted_count; ++i) {
        const RenderTargetKey key = rt_keys[edram_bases_sorted[i].second];
        if (!CanBoundRenderTarget(key)) {
          common_msaa_height = logical_height;
          break;
        }
        common_msaa_height = std::max(common_msaa_height,
            CompactAttachmentOwnerHeight(rt_lengths_tiles[i], key.GetPitchTiles(), msaa_samples));
        const auto existing = render_targets_.find(key);
        if (existing != render_targets_.end() && existing->second) {
          common_msaa_height = std::max(common_msaa_height, existing->second->GetPhysicalHeight());
        }
      }
      common_msaa_height = CompactAttachmentHeight(logical_height, common_msaa_height);
      ResetAccumulatedTargetsIfTooShort(common_msaa_height, true);
    }
    for (u32 i = 0; i < edram_bases_sorted_count; ++i) {
      const u32 rt_bit_index = edram_bases_sorted[i].second;
      const RenderTargetKey rt_key = rt_keys[rt_bit_index];
      u32 required_height = logical_height;
      if (compact_multisampled) {
        required_height = common_msaa_height;
      } else if (compact_single_sample && CanBoundRenderTarget(rt_key)) {
        required_height = std::max(required_draw_height,
            CompactAttachmentOwnerHeight(rt_lengths_tiles[i], rt_key.GetPitchTiles()));
      }
      RenderTarget* render_target = GetOrCreateRenderTarget(rt_key, required_height);
      if (!render_target) {
        return false;
      }
#if REX_PLATFORM_IOS
      if (measure_coverage) {
        // A conservative raster rectangle, in guest pixels, per draw and bound
        // attachment. It measures potential coverage rather than shaded pixels.
        const u32 width = rt_key.GetWidth();
        const u32 height = render_target->GetPhysicalHeight();
        const u32 top = std::min(height, coverage_scissor.offset[1]);
        const u32 left = std::min(width, coverage_scissor.offset[0]);
        const u32 bottom = AttachmentDrawHeight(top, coverage_scissor.extent[1],
                                                std::min(height, raster_height));
        draw_attachment_coverage_.physical_pixels += u64(width) * height;
        draw_attachment_coverage_.raster_bound_pixels +=
            u64(std::min(width - left, coverage_scissor.extent[0])) *
            (std::max(top, bottom) - top);
        ++draw_attachment_coverage_.uses;
        draw_attachment_coverage_.multisampled_uses +=
            rt_key.msaa_samples != xenos::MSAASamples::k1X;
        draw_attachment_coverage_.compact_uses += height < logical_height;
      }
#endif
      rts[rt_bit_index] = render_target;
    }
  }

  if (interlock_barrier_only) {
    // The full barrier may clear the ownership map, so check for an overlap needing it first.
    bool interlock_barrier_needed = false;
    for (u32 i = 0; i < edram_bases_sorted_count; ++i) {
      const std::pair<u32, u32>& rt_base_index = edram_bases_sorted[i];
      if (WouldOwnershipChangeRequireTransfers(rt_keys[rt_base_index.second], 0,
                                               rt_lengths_tiles[i])) {
        interlock_barrier_needed = true;
        break;
      }
    }
    if (interlock_barrier_needed) {
      RequestPixelShaderInterlockBarrier();
    }
  }

  // Transfers are assumed to succeed from here on, even if the implementation fails them.

  for (u32 i = 0; i < edram_bases_sorted_count; ++i) {
    const std::pair<u32, u32>& rt_base_index = edram_bases_sorted[i];
    u32 rt_bit_index = rt_base_index.second;
    ChangeOwnership(rt_keys[rt_bit_index], 0, rt_lengths_tiles[i],
                    interlock_barrier_only ? nullptr : &last_update_transfers_[rt_bit_index]);
  }

  if (interlock_barrier_only) {
    return true;
  }

  for (u32 i = 0; i < 1 + xenos::kMaxColorRenderTargets; ++i) {
    last_update_used_render_targets_[i] =
        (depth_and_color_rts_used_bits & (static_cast<u32>(1) << i)) ? rts[i] : nullptr;
  }
  if (are_accumulated_render_targets_valid_) {
    for (u32 i = 0; i < 1 + xenos::kMaxColorRenderTargets; ++i) {
      RenderTarget* current_rt =
          (depth_and_color_rts_used_bits & (static_cast<u32>(1) << i)) ? rts[i] : nullptr;
      const RenderTarget* accumulated_rt = last_update_accumulated_render_targets_[i];
      if (!accumulated_rt) {
        if (current_rt) {
          are_accumulated_render_targets_valid_ = false;
          break;
        }
        last_update_accumulated_render_targets_[i] = current_rt;
        continue;
      }
      if (current_rt) {
        if (current_rt != accumulated_rt) {
          are_accumulated_render_targets_valid_ = false;
          break;
        }
      } else {
        RenderTargetKey accumulated_rt_key = accumulated_rt->GetKey();
        if (accumulated_rt_key.pitch_tiles_at_32bpp != pitch_tiles_at_32bpp ||
            accumulated_rt_key.msaa_samples != msaa_samples) {
          are_accumulated_render_targets_valid_ = false;
          break;
        }
      }
    }
    for (u32 i = 1; are_accumulated_render_targets_valid_ && i < 1 + xenos::kMaxColorRenderTargets;
         ++i) {
      const RenderTarget* render_target = last_update_accumulated_render_targets_[i];
      if (!render_target) {
        continue;
      }
      for (u32 j = 0; j < i; ++j) {
        if (last_update_accumulated_render_targets_[j] == render_target) {
          are_accumulated_render_targets_valid_ = false;
          break;
        }
      }
    }
  }
  if (!are_accumulated_render_targets_valid_) {
    std::ranges::copy(last_update_used_render_targets_,
                      std::begin(last_update_accumulated_render_targets_));
    are_accumulated_render_targets_valid_ = true;
  }

  return true;
}

u32 RenderTargetCache::GetLastUpdateBoundRenderTargets(u32* depth_and_color_formats_out) const {
  if (GetPath() != Path::kHostRenderTargets) {
    if (depth_and_color_formats_out) {
      std::memset(depth_and_color_formats_out, 0,
                  sizeof(u32) * (1 + xenos::kMaxColorRenderTargets));
    }
    return 0;
  }
  u32 rts_used = 0;
  for (u32 i = 0; i < 1 + xenos::kMaxColorRenderTargets; ++i) {
    const RenderTarget* render_target = last_update_accumulated_render_targets_[i];
    if (!render_target) {
      if (depth_and_color_formats_out) {
        depth_and_color_formats_out[i] = 0;
      }
      continue;
    }
    rts_used |= static_cast<u32>(1) << i;
    if (depth_and_color_formats_out) {
      depth_and_color_formats_out[i] = render_target->GetKey().resource_format;
    }
  }
  return rts_used;
}

u32 RenderTargetCache::GetRenderTargetHeight(u32 pitch_tiles_at_32bpp,
                                             xenos::MSAASamples msaa_samples) const {
  if (!pitch_tiles_at_32bpp) {
    return 0;
  }
  // Down to the beginning of the render target in the next 11 bit EDRAM addressing period.
  u32 tile_rows = (xenos::kEDRAMTileCount + (pitch_tiles_at_32bpp - 1)) / pitch_tiles_at_32bpp;
  // Clamp to the guest limit (tile padding should exceed it) and host limit (padding must not).
  static_assert(!(xenos::kTexture2DCubeMaxWidthHeight % xenos::kEDRAMTileHeightSamples),
                "Maximum guest render target height is assumed to always be a multiple "
                "of an EDRAM tile height");
  u32 max_height_scaled = std::min(xenos::kTexture2DCubeMaxWidthHeight * GetDrawResolutionScaleY(),
                                   GetMaxRenderTargetHeight());
  u32 msaa_samples_y_log2 = static_cast<u32>(msaa_samples >= xenos::MSAASamples::k2X);
  u32 tile_height_samples_scaled = xenos::kEDRAMTileHeightSamples * GetDrawResolutionScaleY();
  tile_rows =
      std::min(tile_rows, (max_height_scaled << msaa_samples_y_log2) / tile_height_samples_scaled);
  REX_ASSERT(tile_rows != 0);
  return tile_rows * (xenos::kEDRAMTileHeightSamples >> msaa_samples_y_log2);
}

void RenderTargetCache::GetHostDepthStoreRectangleDispatch(
    const Transfer::Rectangle& transfer_rectangle, xenos::MSAASamples msaa_samples,
    HostDepthStoreRectangleConstant& rectangle_constant_out, u32& group_count_x_out,
    u32& group_count_y_out) const {
  HostDepthStoreRectangleConstant rectangle_constant;
  // The resolve granularity is 8 pixels, so clearing and tile size are aligned to 8.
  REX_ASSERT((transfer_rectangle.x_pixels & 7) == 0);
  REX_ASSERT((transfer_rectangle.y_pixels & 7) == 0);
  REX_ASSERT((transfer_rectangle.width_pixels & 7) == 0);
  REX_ASSERT((transfer_rectangle.height_pixels & 7) == 0);
  REX_ASSERT(transfer_rectangle.width_pixels != 0);
  rectangle_constant.x_pixels_div_8 = transfer_rectangle.x_pixels >> 3;
  rectangle_constant.y_pixels_div_8 = transfer_rectangle.y_pixels >> 3;
  rectangle_constant.width_pixels_div_8_minus_1 = (transfer_rectangle.width_pixels >> 3) - 1;
  rectangle_constant_out = rectangle_constant;
  // 1 thread group = 64x8 host samples.
  u32 pixel_size_x = GetDrawResolutionScaleX()
                     << static_cast<u32>(msaa_samples >= xenos::MSAASamples::k4X);
  u32 pixel_size_y = GetDrawResolutionScaleY()
                     << static_cast<u32>(msaa_samples >= xenos::MSAASamples::k2X);
  group_count_x_out = (transfer_rectangle.width_pixels * pixel_size_x + 63) >> 6;
  group_count_y_out = (transfer_rectangle.height_pixels * pixel_size_y) >> 3;
}

void RenderTargetCache::GetResolveCopyRectanglesToDump(
    u32 base, u32 row_length, u32 rows, u32 pitch,
    std::vector<ResolveCopyDumpRectangle>& rectangles_out) const {
  rectangles_out.clear();
  REX_ASSERT(row_length <= pitch);
  row_length = std::min(row_length, pitch);
  if (!row_length || !rows) {
    return;
  }
  auto get_rectangles_in_extent = [&](u32 extent_start, u32 extent_end, u32 range_local_offset) {
    auto it = ownership_ranges_.lower_bound(extent_start);
    if (it != ownership_ranges_.cbegin()) {
      auto it_pre = std::prev(it);
      if (it_pre->second.end_tiles > extent_start) {
        it = it_pre;
      }
    }
    for (; it != ownership_ranges_.cend(); ++it) {
      u32 range_global_start = std::max(it->first, extent_start);
      if (range_global_start >= extent_end) {
        break;
      }
      RenderTargetKey rt_key = it->second.render_target;
      if (rt_key.IsEmpty()) {
        continue;
      }
      while (it != ownership_ranges_.cend()) {
        auto it_next = std::next(it);
        if (it_next == ownership_ranges_.cend() || it_next->first >= extent_end ||
            it_next->second.render_target != rt_key) {
          break;
        }
        it = it_next;
      }

      u32 range_local_start =
          range_local_offset + std::max(range_global_start, extent_start) - base;
      u32 range_local_end = range_local_offset + std::min(it->second.end_tiles, extent_end) - base;
      REX_ASSERT(range_local_start < range_local_end);

      u32 rows_start = range_local_start / pitch;
      u32 rows_end = (range_local_end + (pitch - 1)) / pitch;
      u32 row_first_start = range_local_start - rows_start * pitch;
      if (row_first_start >= row_length) {
        if (rows_start + 1 < rows_end) {
          ++rows_start;
          row_first_start = 0;
        } else {
          continue;
        }
      }

      auto it_rt = render_targets_.find(rt_key);
      REX_ASSERT(it_rt != render_targets_.cend());
      REX_ASSERT(it_rt->second != nullptr);
      rectangles_out.emplace_back(
          it_rt->second.get(), rows_start, rows_end - rows_start, row_first_start,
          std::min(pitch - (rows_end * pitch - range_local_end), row_length));
    }
  };
  u32 resolve_area_end = base + (rows - 1) * pitch + row_length;
  get_rectangles_in_extent(base, std::min(resolve_area_end, xenos::kEDRAMTileCount), 0);
  if (resolve_area_end > xenos::kEDRAMTileCount) {
    get_rectangles_in_extent(0, std::min(resolve_area_end & (xenos::kEDRAMTileCount - 1), base),
                             xenos::kEDRAMTileCount);
  }
}

RenderTargetCache::RenderTarget* RenderTargetCache::GetDirectColorResolveTarget(
    const draw_state::ResolveRequest& resolve, draw_state::ResolveCopyShaderIndex shader,
    bool native_2x_msaa, DirectColorResolveConstants& constants) const {
  using CopyShader = draw_state::ResolveCopyShaderIndex;
  const auto& edram = resolve.color_edram_info;
  if (resolve.IsCopyingDepth() ||
      edram.format != static_cast<u32>(xenos::ColorRenderTargetFormat::k_8_8_8_8) ||
      (shader != CopyShader::kFast32bpp1x2xMSAA && shader != CopyShader::kFast32bpp4xMSAA) ||
      resolve.copy_dest_info.copy_dest_array || (resolve.copy_dest_base & 15)) {
    return nullptr;
  }

  u32 base, row_length, rows, pitch;
  resolve.GetCopyEDRAMTileSpan(base, row_length, rows, pitch);
  if (!pitch || !rows || !row_length || row_length > pitch || base >= xenos::kEDRAMTileCount) {
    return nullptr;
  }
  const u32 end = base + (rows - 1) * pitch + row_length;
  auto owner = ownership_ranges_.upper_bound(base);
  if (owner == ownership_ranges_.begin() || end > xenos::kEDRAMTileCount) {
    return nullptr;
  }
  --owner;
  const RenderTargetKey key = owner->second.render_target;
  if (key.IsEmpty() || key.is_depth || key.resource_format != edram.format ||
      key.msaa_samples != edram.msaa_samples || key.GetPitchTiles() != pitch ||
      edram.base_tiles < key.base_tiles) {
    return nullptr;
  }
  // Depth bookkeeping may split a color owner into adjacent ranges.
  while (owner->second.end_tiles < end) {
    auto next_owner = std::next(owner);
    if (next_owner == ownership_ranges_.end() || next_owner->first != owner->second.end_tiles ||
        next_owner->second.render_target != key) {
      return nullptr;
    }
    owner = next_owner;
  }
  const auto target = render_targets_.find(key);
  if (target == render_targets_.end() || !target->second) {
    return nullptr;
  }

  const u32 scale_x = GetDrawResolutionScaleX();
  const u32 scale_y = GetDrawResolutionScaleY();
  const u32 base_relative = edram.base_tiles - key.base_tiles;
  const u32 tile_width = xenos::kEDRAMTileWidthSamples >>
                         static_cast<u32>(key.msaa_samples >= xenos::MSAASamples::k4X);
  const u32 tile_height = xenos::kEDRAMTileHeightSamples >>
                          static_cast<u32>(key.msaa_samples >= xenos::MSAASamples::k2X);
  const u32 x = base_relative % pitch * tile_width + resolve.coordinate_info.edram_offset_x_div_8 * 8;
  const u32 y = base_relative / pitch * tile_height + resolve.coordinate_info.edram_offset_y_div_8 * 8;
  const u32 width = resolve.coordinate_info.width_div_8 * 8;
  const u32 height = resolve.height_div_8 * 8;
  // The direct load uses a rectangle, not wrapped rows in the EDRAM address space.
  if (x + width > key.GetWidth() ||
      y + height > target->second->GetPhysicalHeight()) {
    return nullptr;
  }

  u32 sample = static_cast<u32>(resolve.copy_dest_coordinate_info.copy_sample_select);
  if (key.msaa_samples == xenos::MSAASamples::k2X) {
    sample = draw_state::GetD3D10SampleIndexForGuest2xMSAA(sample, native_2x_msaa);
  } else if (key.msaa_samples == xenos::MSAASamples::k4X) {
    // Xenos specifies the vertical bit first, while the host sample index starts with X.
    sample = (sample >> 1) | ((sample & 1) << 1);
  }
  const auto& dest = resolve.copy_dest_coordinate_info;
  constants = {{x * scale_x, y * scale_y},
               {width * scale_x, height * scale_y},
               {dest.offset_x_div_8 * 8 * scale_x, dest.offset_y_div_8 * 8 * scale_y},
               dest.pitch_aligned_div_32,
               IsDrawResolutionScaled() ? 0 : resolve.copy_dest_base,
               {scale_x, scale_y},
               {edram.fill_half_pixel_offset && !edram.suppress_half_pixel_fill_x ? scale_x / 2 : 0,
                edram.fill_half_pixel_offset && !edram.suppress_half_pixel_fill_y ? scale_y / 2 : 0},
               sample | (static_cast<u32>(resolve.copy_dest_info.copy_dest_endian) << 2) |
                   (static_cast<u32>(resolve.copy_dest_info.copy_dest_swap) << 5)};
  return target->second.get();
}

bool RenderTargetCache::PrepareHostRenderTargetsResolveClear(
    const draw_state::ResolveRequest& resolve_info, Transfer::Rectangle& clear_rectangle_out,
    RenderTarget*& depth_render_target_out, std::vector<Transfer>& depth_transfers_out,
    RenderTarget*& color_render_target_out, std::vector<Transfer>& color_transfers_out) {
  REX_ASSERT(GetPath() == Path::kHostRenderTargets);

  u32 pitch_tiles_at_32bpp;
  u32 base_offset_tiles_at_32bpp;
  xenos::MSAASamples msaa_samples;
  if (resolve_info.IsClearingDepth()) {
    pitch_tiles_at_32bpp = resolve_info.depth_edram_info.pitch_tiles;
    base_offset_tiles_at_32bpp =
        resolve_info.depth_edram_info.base_tiles - resolve_info.depth_original_base;
    msaa_samples = resolve_info.depth_edram_info.msaa_samples;
  } else if (resolve_info.IsClearingColor()) {
    pitch_tiles_at_32bpp = resolve_info.color_edram_info.pitch_tiles;
    base_offset_tiles_at_32bpp =
        resolve_info.color_edram_info.base_tiles - resolve_info.color_original_base;
    if (resolve_info.color_edram_info.format_is_64bpp) {
      REX_ASSERT((pitch_tiles_at_32bpp & 1) == 0);
      pitch_tiles_at_32bpp >>= 1;
      REX_ASSERT((base_offset_tiles_at_32bpp & 1) == 0);
      base_offset_tiles_at_32bpp >>= 1;
    }
    msaa_samples = resolve_info.color_edram_info.msaa_samples;
  } else {
    return false;
  }
  REX_ASSERT(msaa_samples <= xenos::MSAASamples::k4X);
  if (!pitch_tiles_at_32bpp) {
    return false;
  }
  u32 msaa_samples_x_log2 = static_cast<u32>(msaa_samples >= xenos::MSAASamples::k4X);
  u32 msaa_samples_y_log2 = static_cast<u32>(msaa_samples >= xenos::MSAASamples::k2X);
  if (pitch_tiles_at_32bpp > ((xenos::kTexture2DCubeMaxWidthHeight << msaa_samples_x_log2) +
                              (xenos::kEDRAMTileWidthSamples - 1)) /
                                 xenos::kEDRAMTileWidthSamples) {
    REXGPU_FAIL(false,
                "Surface pitch in 80-sample groups {} at {}x MSAA larger than the "
                "maximum texture width {} specified by the guest in a resolve",
                pitch_tiles_at_32bpp, static_cast<u32>(1) << static_cast<u32>(msaa_samples),
                xenos::kTexture2DCubeMaxWidthHeight);
  }
  u32 pitch_pixels = pitch_tiles_at_32bpp * (xenos::kEDRAMTileWidthSamples >> msaa_samples_x_log2);
  u32 pitch_pixels_scaled = pitch_pixels * GetDrawResolutionScaleX();
  u32 max_render_target_width = GetMaxRenderTargetWidth();
  if (pitch_pixels_scaled > max_render_target_width) {
    REXGPU_FAIL(false,
                "Surface pitch aligned to EDRAM tiles and resolution scaled {} larger "
                "than the maximum host render target width {} in a resolve",
                pitch_pixels_scaled, max_render_target_width);
  }

  u32 render_target_height_pixels = GetRenderTargetHeight(pitch_tiles_at_32bpp, msaa_samples);
  u32 base_offset_rows_at_32bpp = base_offset_tiles_at_32bpp / pitch_tiles_at_32bpp;
  Transfer::Rectangle clear_rectangle;
  clear_rectangle.x_pixels =
      std::min((base_offset_tiles_at_32bpp - base_offset_rows_at_32bpp * pitch_tiles_at_32bpp) *
                       (xenos::kEDRAMTileWidthSamples >> msaa_samples_x_log2) +
                   (static_cast<u32>(resolve_info.coordinate_info.edram_offset_x_div_8) << 3),
               pitch_pixels);
  clear_rectangle.y_pixels =
      std::min(base_offset_rows_at_32bpp * (xenos::kEDRAMTileHeightSamples >> msaa_samples_y_log2) +
                   (static_cast<u32>(resolve_info.coordinate_info.edram_offset_y_div_8) << 3),
               render_target_height_pixels);
  clear_rectangle.width_pixels =
      std::min(static_cast<u32>(resolve_info.coordinate_info.width_div_8) << 3,
               pitch_pixels - clear_rectangle.x_pixels);
  clear_rectangle.height_pixels = std::min(static_cast<u32>(resolve_info.height_div_8) << 3,
                                           render_target_height_pixels - clear_rectangle.y_pixels);
  if (!clear_rectangle.width_pixels || !clear_rectangle.height_pixels) {
    return false;
  }

  u32 clear_start_tiles_at_32bpp =
      ((clear_rectangle.y_pixels << msaa_samples_y_log2) / xenos::kEDRAMTileHeightSamples) *
          pitch_tiles_at_32bpp +
      (clear_rectangle.x_pixels << msaa_samples_x_log2) / xenos::kEDRAMTileWidthSamples;
  u32 clear_length_tiles_at_32bpp =
      (((clear_rectangle.y_pixels + clear_rectangle.height_pixels - 1) << msaa_samples_y_log2) /
       xenos::kEDRAMTileHeightSamples) *
          pitch_tiles_at_32bpp +
      ((clear_rectangle.x_pixels + clear_rectangle.width_pixels - 1) << msaa_samples_x_log2) /
          xenos::kEDRAMTileWidthSamples +
      1 - clear_start_tiles_at_32bpp;
  // The cleared range can reach from the base in the current 11 tile index bits to the next 11.
  u32 depth_clear_start_tiles_base_relative = 0;
  u32 depth_clear_length_tiles = 0;
  if (resolve_info.IsClearingDepth()) {
    depth_clear_start_tiles_base_relative =
        std::min(clear_start_tiles_at_32bpp, xenos::kEDRAMTileCount);
    depth_clear_length_tiles =
        std::min(clear_start_tiles_at_32bpp + clear_length_tiles_at_32bpp, xenos::kEDRAMTileCount) -
        depth_clear_start_tiles_base_relative;
  }
  u32 color_clear_start_tiles_base_relative = 0;
  u32 color_clear_length_tiles = 0;
  if (resolve_info.IsClearingColor()) {
    color_clear_start_tiles_base_relative =
        std::min(clear_start_tiles_at_32bpp << resolve_info.color_edram_info.format_is_64bpp,
                 xenos::kEDRAMTileCount);
    color_clear_length_tiles = std::min((clear_start_tiles_at_32bpp + clear_length_tiles_at_32bpp)
                                            << resolve_info.color_edram_info.format_is_64bpp,
                                        xenos::kEDRAMTileCount) -
                               color_clear_start_tiles_base_relative;
  }
  if (depth_clear_length_tiles && color_clear_length_tiles) {
    u32 depth_clear_start_tiles_wrapped =
        (resolve_info.depth_original_base + depth_clear_start_tiles_base_relative) &
        (xenos::kEDRAMTileCount - 1);
    u32 color_clear_start_tiles_wrapped =
        (resolve_info.color_original_base + color_clear_start_tiles_base_relative) &
        (xenos::kEDRAMTileCount - 1);
    depth_clear_length_tiles =
        std::min(depth_clear_length_tiles,
                 ((color_clear_start_tiles_wrapped < depth_clear_start_tiles_wrapped)
                      ? xenos::kEDRAMTileCount
                      : 0) +
                     color_clear_start_tiles_wrapped - depth_clear_start_tiles_wrapped);
    color_clear_length_tiles =
        std::min(color_clear_length_tiles,
                 ((depth_clear_start_tiles_wrapped < color_clear_start_tiles_wrapped)
                      ? xenos::kEDRAMTileCount
                      : 0) +
                     depth_clear_start_tiles_wrapped - color_clear_start_tiles_wrapped);
  }

  RenderTargetKey depth_render_target_key;
  RenderTarget* depth_render_target = nullptr;
  if (depth_clear_length_tiles) {
    depth_render_target_key.base_tiles = resolve_info.depth_original_base;
    depth_render_target_key.pitch_tiles_at_32bpp = pitch_tiles_at_32bpp;
    depth_render_target_key.msaa_samples = msaa_samples;
    depth_render_target_key.is_depth = 1;
    depth_render_target_key.resource_format = resolve_info.depth_edram_info.format;
    const u32 required_height = CanBoundRenderTarget(depth_render_target_key)
        ? std::max(clear_rectangle.y_pixels + clear_rectangle.height_pixels,
                   CompactAttachmentOwnerHeight(depth_clear_start_tiles_base_relative +
                                                    depth_clear_length_tiles,
                                                depth_render_target_key.GetPitchTiles(), msaa_samples))
        : render_target_height_pixels;
    depth_render_target = GetOrCreateRenderTarget(depth_render_target_key, required_height);
    if (!depth_render_target) {
      depth_render_target_key = RenderTargetKey();
      depth_clear_length_tiles = 0;
    }
  }
  RenderTargetKey color_render_target_key;
  RenderTarget* color_render_target = nullptr;
  if (color_clear_length_tiles) {
    color_render_target_key.base_tiles = resolve_info.color_original_base;
    color_render_target_key.pitch_tiles_at_32bpp = pitch_tiles_at_32bpp;
    color_render_target_key.msaa_samples = msaa_samples;
    color_render_target_key.is_depth = 0;
    color_render_target_key.resource_format = static_cast<u32>(GetColorResourceFormat(
        static_cast<xenos::ColorRenderTargetFormat>(resolve_info.color_edram_info.format)));
    const u32 required_height = CanBoundRenderTarget(color_render_target_key)
        ? std::max(clear_rectangle.y_pixels + clear_rectangle.height_pixels,
                   CompactAttachmentOwnerHeight(color_clear_start_tiles_base_relative +
                                                    color_clear_length_tiles,
                                                color_render_target_key.GetPitchTiles(), msaa_samples))
        : render_target_height_pixels;
    color_render_target = GetOrCreateRenderTarget(color_render_target_key, required_height);
    if (!color_render_target) {
      color_render_target_key = RenderTargetKey();
      color_clear_length_tiles = 0;
    }
  }
  if (!depth_clear_length_tiles && !color_clear_length_tiles) {
    return false;
  }

  clear_rectangle_out = clear_rectangle;
  depth_render_target_out = depth_render_target;
  depth_transfers_out.clear();
  if (depth_render_target) {
    ChangeOwnership(depth_render_target_key, depth_clear_start_tiles_base_relative,
                    depth_clear_length_tiles, &depth_transfers_out, &clear_rectangle);
  }
  color_render_target_out = color_render_target;
  color_transfers_out.clear();
  if (color_render_target) {
    ChangeOwnership(color_render_target_key, color_clear_start_tiles_base_relative,
                    color_clear_length_tiles, &color_transfers_out, &clear_rectangle);
  }
  return true;
}

void RenderTargetCache::SetKnownZeroStencilTiles(u32 start_tiles, u32 end_tiles, bool known_zero) {
  for (u32 tile = start_tiles; tile < end_tiles; ++tile) {
    known_zero_stencil_tiles_.set(tile, known_zero);
  }
}

void RenderTargetCache::SetOwnedStencilTiles(RenderTargetKey key, u32 start_tiles, u32 end_tiles,
                                            bool known_zero) {
  for (auto owner = std::prev(ownership_ranges_.upper_bound(start_tiles));
       owner != ownership_ranges_.end() && owner->first < end_tiles; ++owner) {
    if (owner->second.render_target == key) {
      SetKnownZeroStencilTiles(std::max(start_tiles, owner->first),
                               std::min(end_tiles, owner->second.end_tiles), known_zero);
    }
  }
}

bool RenderTargetCache::IsStencilRangeKnownZero(u32 start_tiles, u32 end_tiles) const {
  for (u32 tile = start_tiles; tile < end_tiles; ++tile) {
    if (!known_zero_stencil_tiles_.test(tile)) {
      return false;
    }
  }
  return true;
}

void RenderTargetCache::RecordStencilClear(RenderTargetKey key,
                                           const Transfer::Rectangle& rectangle, u8 stencil) {
  if (!track_known_zero_stencil_ || !key.is_depth || !rectangle.width_pixels ||
      !rectangle.height_pixels) {
    return;
  }
  const u32 tile_width = xenos::kEDRAMTileWidthSamples >>
                         static_cast<u32>(key.msaa_samples >= xenos::MSAASamples::k4X);
  const u32 tile_height = xenos::kEDRAMTileHeightSamples >>
                         static_cast<u32>(key.msaa_samples >= xenos::MSAASamples::k2X);
  const u32 pitch = key.GetPitchTiles();
  const bool known_zero = stencil == 0;
  // A zero clear establishes proof only on whole tiles. A partial nonzero clear spoils proof.
  const u32 x_start = (rectangle.x_pixels + (known_zero ? tile_width - 1 : 0)) / tile_width;
  const u32 y_start = (rectangle.y_pixels + (known_zero ? tile_height - 1 : 0)) / tile_height;
  const u32 x_end = std::min(pitch, (rectangle.x_pixels + rectangle.width_pixels +
                                     (known_zero ? 0 : tile_width - 1)) / tile_width);
  const u32 y_end = (rectangle.y_pixels + rectangle.height_pixels +
                     (known_zero ? 0 : tile_height - 1)) / tile_height;
  if (x_start >= x_end) {
    return;
  }
  for (u32 y = y_start; y < y_end; ++y) {
    const u32 local_start = y * pitch + x_start;
    if (local_start >= xenos::kEDRAMTileCount) {
      break;
    }
    const u32 start = (key.base_tiles + local_start) & (xenos::kEDRAMTileCount - 1);
    const u32 end = start + std::min(x_end - x_start, xenos::kEDRAMTileCount - local_start);
    SetOwnedStencilTiles(key, start, std::min(end, xenos::kEDRAMTileCount), known_zero);
    if (end > xenos::kEDRAMTileCount) {
      SetOwnedStencilTiles(key, 0, end - xenos::kEDRAMTileCount, known_zero);
    }
  }
}

void RenderTargetCache::RecordZeroStencilTransfer(RenderTargetKey key, const Transfer& transfer,
                                                  const Transfer::Rectangle* resolve_clear_cutout) {
  if (!track_known_zero_stencil_ || !transfer.stencil_known_zero) {
    return;
  }
  if (!resolve_clear_cutout) {
    SetOwnedStencilTiles(key, transfer.start_tiles, transfer.end_tiles, true);
    return;
  }
  Transfer::Rectangle rectangles[Transfer::kMaxRectanglesWithCutout];
  const u32 count = transfer.GetRectangles(key.base_tiles, key.GetPitchTiles(), key.msaa_samples,
                                           false, rectangles, resolve_clear_cutout);
  for (u32 i = 0; i < count; ++i) {
    RecordStencilClear(key, rectangles[i], 0);
  }
}

void RenderTargetCache::InvalidateStencilAfterDraw(
    xenos::reg::RB_DEPTHCONTROL normalized_depth_control) {
  if (!track_known_zero_stencil_ || !normalized_depth_control.stencil_enable ||
      !last_update_used_render_targets_[0]) {
    return;
  }
  const auto& regs = GetRegisterFile();
  const auto depth_control = normalized_depth_control;
  const auto front = regs.Get<xenos::reg::RB_STENCILREFMASK>();
  u32 write_mask = front.stencilwritemask;
  u32 reference = front.stencilref;
  if (depth_control.backface_enable) {
    const auto back = regs.Get<xenos::reg::RB_STENCILREFMASK>(xenos::Register::RB_STENCILREFMASK_BF);
    // Some hosts use the same mask and reference on both faces. Include either selection.
    write_mask |= back.stencilwritemask;
    reference |= back.stencilref;
  }
  if (!write_mask) {
    return;
  }
  const auto changes_zero = [&](xenos::StencilOp op) {
    switch (op) {
      case xenos::StencilOp::kKeep:
      case xenos::StencilOp::kZero:
        return false;
      case xenos::StencilOp::kReplace:
        return (reference & write_mask) != 0;
      default:
        return true;
    }
  };
  if (changes_zero(depth_control.stencilfail) || changes_zero(depth_control.stencilzpass) ||
      changes_zero(depth_control.stencilzfail) ||
      (depth_control.backface_enable &&
       (changes_zero(depth_control.stencilfail_bf) || changes_zero(depth_control.stencilzpass_bf) ||
        changes_zero(depth_control.stencilzfail_bf)))) {
    const RenderTargetKey key = last_update_used_render_targets_[0]->GetKey();
    // The possible write extent may be larger than the estimated draw footprint.
    SetOwnedStencilTiles(key, 0, xenos::kEDRAMTileCount, false);
  }
}

void RenderTargetCache::PixelShaderInterlockFullEDRAMBarrierPlaced() {
  REX_ASSERT(GetPath() == Path::kPixelShaderInterlock);
  OwnershipRange empty_range(xenos::kEDRAMTileCount, RenderTargetKey(), RenderTargetKey(),
                             RenderTargetKey());
  if (ownership_ranges_.size() == 1) {
    REX_ASSERT(!ownership_ranges_.begin()->first);
    OwnershipRange& all_edram_range = ownership_ranges_.begin()->second;
    REX_ASSERT(all_edram_range.end_tiles == xenos::kEDRAMTileCount);
    all_edram_range = empty_range;
    return;
  }
  ownership_ranges_.clear();
  ownership_ranges_.emplace(0, empty_range);
}

bool RenderTargetCache::CanBoundRenderTarget(RenderTargetKey key) const {
#if REX_PLATFORM_XBOX_UWP
  if (key.msaa_samples != xenos::MSAASamples::k1X && SupportsCompactMultisampledTargets()) {
    return key.is_depth || key.GetColorFormat() == xenos::ColorRenderTargetFormat::k_8_8_8_8 ||
           key.GetColorFormat() == xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA;
  }
#endif
#if REX_PLATFORM_IOS
  if (key.is_depth) {
    return key.msaa_samples == xenos::MSAASamples::k1X &&
           settings_.compact_rgba8_render_targets.Get() && SupportsCompactDepthStencil();
  }
#endif
  return !key.is_depth && key.msaa_samples == xenos::MSAASamples::k1X &&
         key.GetColorFormat() == xenos::ColorRenderTargetFormat::k_8_8_8_8 &&
         settings_.compact_rgba8_render_targets.Get() && SupportsCompactRenderTargets();
}

void RenderTargetCache::ResetAccumulatedTargetsIfTooShort(u32 height, bool require_equal_height) {
  if (!are_accumulated_render_targets_valid_) {
    return;
  }
  for (const RenderTarget* target : last_update_accumulated_render_targets_) {
    if (target && (require_equal_height ? target->GetPhysicalHeight() != height
                                        : target->GetKey().msaa_samples == xenos::MSAASamples::k1X &&
                                              target->GetPhysicalHeight() < height)) {
      ResetAccumulatedRenderTargets();
      return;
    }
  }
}

RenderTargetCache::RenderTarget* RenderTargetCache::FindOrCreateRenderTarget(
    RenderTargetKey key, u32 required_height) {
  REX_ASSERT(GetPath() == Path::kHostRenderTargets);
  const bool bounded = CanBoundRenderTarget(key);
  const bool bounded_multisampled = bounded && key.msaa_samples != xenos::MSAASamples::k1X;
  auto existing = render_targets_.find(key);
  if (existing != render_targets_.end()) {
    auto& current = existing->second;
    if (!bounded || !current || required_height <= current->GetPhysicalHeight()) {
      return current.get();
    }
    const u32 previous_height = current->GetPhysicalHeight();
    const u32 logical_height = GetRenderTargetHeight(key.pitch_tiles_at_32bpp, key.msaa_samples);
    if (previous_height == logical_height) {
      return current.get();
    }
    const u32 new_height = CompactAttachmentHeight(logical_height, required_height, previous_height,
                                                   !REX_PLATFORM_IOS && !bounded_multisampled);
    auto replacement = CreateRenderTarget(key, new_height);
    if (!replacement) {
      REXGPU_ERROR("Failed to grow {} render target at EDRAM base {} from {} to {} rows",
                   key.is_depth ? "depth/stencil" : "RGBA8", static_cast<u32>(key.base_tiles),
                   previous_height, new_height);
      return nullptr;
    }
#if REX_PLATFORM_XBOX_UWP
    if (bounded_multisampled) {
      if (!CopyMultisampledRenderTargetPrefix(*current, *replacement)) {
        // Some copy commands may already reference the abandoned replacement.
        RetireRenderTarget(std::move(replacement));
        return nullptr;
      }
    } else
#endif
    {
      CopyRenderTargetPrefix(*current, *replacement);
    }
    auto retired = std::exchange(current, std::move(replacement));
    std::ranges::fill(last_update_used_render_targets_, nullptr);
    std::ranges::fill(last_update_accumulated_render_targets_, nullptr);
    ResetAccumulatedRenderTargets();
    RetireRenderTarget(std::move(retired));
    REXGPU_INFO("Grew {} render target at EDRAM base {} from {} to {} rows for {} required rows",
                key.is_depth ? "depth/stencil" : "RGBA8", static_cast<u32>(key.base_tiles),
                previous_height, new_height, required_height);
    return current.get();
  }

  const u32 logical_height = GetRenderTargetHeight(key.pitch_tiles_at_32bpp, key.msaa_samples);
  u32 height = bounded ? CompactAttachmentHeight(logical_height, required_height) : logical_height;
  std::unique_ptr<RenderTarget> created = CreateRenderTarget(key, height);
  if (!created && height < logical_height && !bounded_multisampled) {
    height = logical_height;
    created = CreateRenderTarget(key, height);
  }
  RenderTarget* render_target = created.get();
  const u32 width = key.GetWidth();
  if (render_target) {
    REXGPU_DEBUG(
        "Created a {}x{} {}xMSAA {} render target with guest format {} at "
        "EDRAM base {}",
        width, height, static_cast<u32>(1) << static_cast<u32>(key.msaa_samples),
        key.is_depth ? "depth" : "color", static_cast<u32>(key.resource_format),
        static_cast<u32>(key.base_tiles));
    if (height < logical_height && !key.is_depth && !bounded_multisampled) {
      const u64 row_bytes = u64(width) * GetDrawResolutionScaleX() * GetDrawResolutionScaleY() * 4;
      REXGPU_INFO("Compact RGBA8 render target at EDRAM base {}: {} of {} rows, {} raw bytes saved",
                  static_cast<u32>(key.base_tiles), height, logical_height,
                  (logical_height - height) * row_bytes);
    }
  } else {
    REXGPU_ERROR(
        "Failed to create a {}x{} {}xMSAA {} render target with guest format "
        "{} at EDRAM base {}",
        width, height, static_cast<u32>(1) << static_cast<u32>(key.msaa_samples),
        key.is_depth ? "depth" : "color", static_cast<u32>(key.resource_format),
        static_cast<u32>(key.base_tiles));
  }
  bool cache_failure = !bounded;
#if REX_PLATFORM_XBOX_UWP
  cache_failure = cache_failure && CacheRenderTargetCreationFailure();
#endif
  if (render_target || cache_failure) {
    render_targets_.emplace(key, std::move(created));
  }
  return render_target;
}

bool RenderTargetCache::WouldOwnershipChangeRequireTransfers(RenderTargetKey dest,
                                                             u32 start_tiles_base_relative,
                                                             u32 length_tiles) const {
  // xenos::kEDRAMTileCount with length 0 is valid when both start and end are clamped to it.
  REX_ASSERT(start_tiles_base_relative <=
             (xenos::kEDRAMTileCount - static_cast<u32>(length_tiles != 0)));
  REX_ASSERT(length_tiles <= xenos::kEDRAMTileCount);
  if (length_tiles == 0) {
    return false;
  }
  bool host_depth_encoding_different = dest.is_depth && GetPath() == Path::kHostRenderTargets &&
                                       IsHostDepthEncodingDifferent(dest.GetDepthFormat());
  auto would_require_transfers_in_extent = [&](u32 extent_start, u32 extent_end) -> bool {
    auto it = ownership_ranges_.lower_bound(extent_start);
    if (it != ownership_ranges_.begin()) {
      auto it_pre = std::prev(it);
      if (it_pre->second.end_tiles > extent_start) {
        it = it_pre;
      }
    }
    for (; it != ownership_ranges_.end(); ++it) {
      if (it->first >= extent_end) {
        break;
      }
      if (it->second.IsOwnedBy(dest, host_depth_encoding_different)) {
        continue;
      }
      RenderTargetKey transfer_source = it->second.render_target;
      if (!transfer_source.IsEmpty() && transfer_source != dest) {
        return true;
      }
    }
    return false;
  };
  // start_tiles_base_relative may be in the next 11 bit period, so wrap the start tile.
  u32 start_tiles = (dest.base_tiles + start_tiles_base_relative) & (xenos::kEDRAMTileCount - 1);
  u32 end_tiles = start_tiles + length_tiles;
  if (would_require_transfers_in_extent(start_tiles, std::min(end_tiles, xenos::kEDRAMTileCount))) {
    return true;
  }
  if (end_tiles > xenos::kEDRAMTileCount) {
    if (would_require_transfers_in_extent(
            0, std::min(end_tiles & (xenos::kEDRAMTileCount - 1), start_tiles))) {
      return true;
    }
  }
  return false;
}

void RenderTargetCache::ChangeOwnership(RenderTargetKey dest, u32 start_tiles_base_relative,
                                        u32 length_tiles,
                                        std::vector<Transfer>* transfers_append_out,
                                        const Transfer::Rectangle* resolve_clear_cutout) {
  // xenos::kEDRAMTileCount with length 0 is valid when both start and end are clamped to it.
  REX_ASSERT(start_tiles_base_relative <=
             (xenos::kEDRAMTileCount - static_cast<u32>(length_tiles != 0)));
  REX_ASSERT(length_tiles <= xenos::kEDRAMTileCount);
  if (length_tiles == 0) {
    return;
  }
  u32 dest_pitch_tiles = dest.GetPitchTiles();
  bool dest_is_64bpp = dest.Is64bpp();
#ifndef NDEBUG
  if (transfers_append_out && CanBoundRenderTarget(dest)) {
    const auto target = render_targets_.find(dest);
    REX_ASSERT(target != render_targets_.end() && target->second);
    REX_ASSERT(target->second->GetPhysicalHeight() >=
               std::min(GetRenderTargetHeight(dest.pitch_tiles_at_32bpp, dest.msaa_samples),
                        CompactAttachmentOwnerHeight(start_tiles_base_relative + length_tiles,
                                                     dest_pitch_tiles, dest.msaa_samples)));
  }
#endif
  bool host_depth_encoding_different = dest.is_depth && GetPath() == Path::kHostRenderTargets &&
                                       IsHostDepthEncodingDifferent(dest.GetDepthFormat());
  auto change_ownership_in_extent = [&](u32 extent_start, u32 extent_end) {
    auto it = ownership_ranges_.lower_bound(extent_start);
    if (it != ownership_ranges_.begin()) {
      auto it_pre = std::prev(it);
      if (it_pre->second.end_tiles > extent_start &&
          !it_pre->second.IsOwnedBy(dest, host_depth_encoding_different)) {
        ownership_ranges_.emplace(extent_start, it_pre->second);
        it_pre->second.end_tiles = extent_start;
        it = std::next(it_pre);
      }
    }
    while (it != ownership_ranges_.end()) {
      if (it->first >= extent_end) {
        break;
      }
      if (it->second.IsOwnedBy(dest, host_depth_encoding_different)) {
        ++it;
        continue;
      }
      if (it->second.end_tiles > extent_end) {
        ownership_ranges_.emplace(extent_end, it->second);
        it->second.end_tiles = extent_end;
      }
      const u32 changed_end_tiles = std::min(it->second.end_tiles, extent_end);
      if (transfers_append_out) {
        RenderTargetKey transfer_source = it->second.render_target;
        if (!transfer_source.IsEmpty() && transfer_source != dest) {
          const u32 transfer_end_tiles = changed_end_tiles;
          if (!resolve_clear_cutout ||
              Transfer::GetRangeRectangles(it->first, transfer_end_tiles, dest.base_tiles,
                                           dest_pitch_tiles, dest.msaa_samples, dest_is_64bpp,
                                           nullptr, resolve_clear_cutout)) {
            const bool stencil_known_zero = track_known_zero_stencil_ && dest.is_depth &&
                                            transfer_source.is_depth &&
                                            IsStencilRangeKnownZero(it->first, transfer_end_tiles);
            RenderTargetKey transfer_host_depth_source =
                host_depth_encoding_different
                    ? it->second.GetHostDepthRenderTarget(dest.GetDepthFormat())
                    : RenderTargetKey();
            if (transfer_host_depth_source == transfer_source) {
              transfer_host_depth_source = RenderTargetKey();
            }
            if (!transfers_append_out->empty() &&
                transfers_append_out->back().end_tiles == it->first &&
                transfers_append_out->back().source->GetKey() == transfer_source &&
                transfers_append_out->back().stencil_known_zero == stencil_known_zero &&
                ((transfers_append_out->back().host_depth_source == nullptr) ==
                 transfer_host_depth_source.IsEmpty()) &&
                (transfer_host_depth_source.IsEmpty() ||
                 transfers_append_out->back().host_depth_source->GetKey() ==
                     transfer_host_depth_source)) {
              transfers_append_out->back().end_tiles = transfer_end_tiles;
            } else {
              auto transfer_source_rt_it = render_targets_.find(transfer_source);
              if (transfer_source_rt_it != render_targets_.end()) {
                REX_ASSERT(transfer_source_rt_it->second != nullptr);
                auto transfer_host_depth_source_rt_it =
                    !transfer_host_depth_source.IsEmpty()
                        ? render_targets_.find(transfer_host_depth_source)
                        : render_targets_.end();
                if (transfer_host_depth_source.IsEmpty() ||
                    transfer_host_depth_source_rt_it != render_targets_.end()) {
                  REX_ASSERT(!(transfer_host_depth_source_rt_it != render_targets_.end() &&
                               !transfer_host_depth_source_rt_it->second));
                  transfers_append_out->emplace_back(
                      it->first, transfer_end_tiles, transfer_source_rt_it->second.get(),
                      transfer_host_depth_source_rt_it != render_targets_.end()
                          ? transfer_host_depth_source_rt_it->second.get()
                          : nullptr,
                      stencil_known_zero);
                }
              }
            }
          }
        }
      }
      if (track_known_zero_stencil_) {
        // The new owner establishes proof only after recording an effective stencil clear.
        SetKnownZeroStencilTiles(it->first, changed_end_tiles, false);
      }
      it->second.render_target = dest;
      if (host_depth_encoding_different) {
        it->second.GetHostDepthRenderTarget(dest.GetDepthFormat()) = dest;
      }
      std::map<u32, OwnershipRange>::iterator it_next;
      if (it != ownership_ranges_.end()) {
        it_next = std::next(it);
        if (it_next != ownership_ranges_.end() && it_next->second.AreOwnersSame(it->second)) {
          it->second.end_tiles = it_next->second.end_tiles;
          auto it_after = std::next(it_next);
          ownership_ranges_.erase(it_next);
          it_next = it_after;
        }
      } else {
        it_next = ownership_ranges_.end();
      }
      // Merge with the previous range only after merging with the next, to get the correct end.
      if (it != ownership_ranges_.begin()) {
        auto it_prev = std::prev(it);
        if (it_prev->second.AreOwnersSame(it->second)) {
          it_prev->second.end_tiles = it->second.end_tiles;
          ownership_ranges_.erase(it);
        }
      }
      it = it_next;
    }
  };
  // start_tiles_base_relative may be in the next 11 bit period, so wrap the start tile.
  u32 start_tiles = (dest.base_tiles + start_tiles_base_relative) & (xenos::kEDRAMTileCount - 1);
  u32 end_tiles = start_tiles + length_tiles;
  change_ownership_in_extent(start_tiles, std::min(end_tiles, xenos::kEDRAMTileCount));
  if (end_tiles > xenos::kEDRAMTileCount) {
    change_ownership_in_extent(0, std::min(end_tiles & (xenos::kEDRAMTileCount - 1), start_tiles));
  }
}

}  // namespace rex::gpu
