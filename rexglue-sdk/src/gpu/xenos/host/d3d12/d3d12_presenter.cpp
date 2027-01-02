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

#include <rex/diagnostics/compile_trace.h>
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <memory>
#include <system_error>
#include <utility>

#include <rex/assert.h>
#include <rex/logging/log_category.h>
#include <rex/math.h>
#include <rex/platform/thread.h>
#include "gpu/xenos/host/d3d12/d3d12_presenter.h"
#include "gpu/xenos/host/d3d12/present_result.h"
#include "gpu/xenos/host/d3d12/d3d12_provider.h"
#include "gpu/xenos/host/d3d12/d3d12_objects.h"
#include <rex/utility.h>
#include <rex/settings_registry.h>

#include "gpu/xenos/host/present_policy.h"

#if REX_PLATFORM_XBOX_UWP
#include <GamingDeviceInformation.h>
#endif

namespace rex::gpu::d3d12 {

namespace shaders {
#include "gpu/xenos/host/shaders/bytecode/d3d12_5_1/guest_output_bilinear_dither_ps.h"
#include "gpu/xenos/host/shaders/bytecode/d3d12_5_1/guest_output_bilinear_ps.h"
#include "gpu/xenos/host/shaders/bytecode/d3d12_5_1/guest_output_triangle_strip_rect_vs.h"
}  // namespace shaders

bool D3D12Presenter::CaptureGuestOutput(CaptureImage& image_out) {
  Microsoft::WRL::ComPtr<ID3D12Resource> guest_output_resource;
  u32 guest_output_mailbox_index;
  auto guest_output_consumer_lock = ConsumeGuestOutput(guest_output_mailbox_index, nullptr, nullptr);
  if (guest_output_mailbox_index != UINT32_MAX) {
    guest_output_resource = guest_output_resources_[guest_output_mailbox_index].second;
  }
  // With a separate paint queue, keep painters out until the capture's COPY_SOURCE transition
  // has been reversed on the guest queue. The acquired slot also excludes the refresh writer.
  if (!isolated_paint_queue_) {
    guest_output_consumer_lock.unlock();
  }
  if (!guest_output_resource) {
    return false;
  }

  ID3D12Device* device = provider_.GetDevice();

  D3D12_RESOURCE_DESC texture_desc = guest_output_resource->GetDesc();
  D3D12_TEXTURE_COPY_LOCATION copy_dest;
  UINT64 copy_dest_size;
  device->GetCopyableFootprints(&texture_desc, 0, 1, 0, &copy_dest.PlacedFootprint, nullptr,
                                nullptr, &copy_dest_size);

  D3D12_RESOURCE_DESC buffer_desc;
  objects::FillBufferResourceDesc(buffer_desc, copy_dest_size, D3D12_RESOURCE_FLAG_NONE);
  Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
  // Create zeroed not to leak data in the row padding.
  if (FAILED(device->CreateCommittedResource(&objects::kHeapPropertiesReadback, D3D12_HEAP_FLAG_NONE,
                                             &buffer_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                             IID_PPV_ARGS(&buffer)))) {
    REXLOG_ERROR("D3D12Presenter: Failed to create the guest output capture buffer");
    return false;
  }

  {
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> command_allocator;
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              IID_PPV_ARGS(&command_allocator)))) {
      REXLOG_ERROR(
          "D3D12Presenter: Failed to create the guest output capturing command "
          "allocator");
      return false;
    }
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> command_list;
    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, command_allocator.Get(),
                                         nullptr, IID_PPV_ARGS(&command_list)))) {
      REXLOG_ERROR(
          "D3D12Presenter: Failed to create the guest output capturing command "
          "list");
      return false;
    }

    D3D12_RESOURCE_BARRIER barrier;
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = guest_output_resource.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = kGuestOutputInternalState;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    if constexpr (kGuestOutputInternalState != D3D12_RESOURCE_STATE_COPY_SOURCE) {
      command_list->ResourceBarrier(1, &barrier);
    }
    copy_dest.pResource = buffer.Get();
    copy_dest.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    D3D12_TEXTURE_COPY_LOCATION copy_source;
    copy_source.pResource = guest_output_resource.Get();
    copy_source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    copy_source.SubresourceIndex = 0;
    command_list->CopyTextureRegion(&copy_dest, 0, 0, 0, &copy_source, nullptr);
    if constexpr (kGuestOutputInternalState != D3D12_RESOURCE_STATE_COPY_SOURCE) {
      std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
      command_list->ResourceBarrier(1, &barrier);
    }
    if (FAILED(command_list->Close())) {
      REXLOG_ERROR(
          "D3D12Presenter: Failed to close the guest output capturing command "
          "list");
      return false;
    }

    ID3D12CommandQueue* direct_queue = provider_.GetDirectQueue();

    // Make sure that if any work is submitted, any `return` will cause an await
    // before releasing the command allocator / list and the resource the RAII
    // way in the destruction of the submission tracker - so create after the
    // objects referenced in the submission - but don't submit anything if
    // failed to initialize the fence.
    D3D12SubmissionTracker submission_tracker;
    if (!submission_tracker.Initialize(device, direct_queue)) {
      return false;
    }
    if (isolated_paint_queue_ &&
        FAILED(paint_context_.paint_submission_tracker.EnqueueWait(
            direct_queue, guest_output_paint_submissions_[guest_output_mailbox_index].load(
                              std::memory_order_acquire)))) {
      return false;
    }
    ID3D12CommandList* execute_command_list = command_list.Get();
    direct_queue->ExecuteCommandLists(1, &execute_command_list);
    if (!submission_tracker.NextSubmission()) {
      REXLOG_ERROR("D3D12Presenter: Failed to signal the guest output capturing fence");
      return false;
    }
    if (!submission_tracker.AwaitAllSubmissionsCompletion()) {
      REXLOG_ERROR("D3D12Presenter: Failed to await the guest output capturing fence");
      return false;
    }
  }
  if (guest_output_consumer_lock.owns_lock()) {
    guest_output_consumer_lock.unlock();
  }

  D3D12_RANGE read_range;
  read_range.Begin = copy_dest.PlacedFootprint.Offset;
  read_range.End = copy_dest_size;
  void* mapping;
  if (FAILED(buffer->Map(0, &read_range, &mapping))) {
    REXLOG_ERROR("D3D12Presenter: Failed to map the guest output capture buffer");
    return false;
  }
  image_out.width = uint32_t(texture_desc.Width);
  image_out.height = uint32_t(texture_desc.Height);
  image_out.stride = sizeof(uint32_t) * image_out.width;
  image_out.data.resize(image_out.stride * image_out.height);
  uint32_t* image_out_pixels = reinterpret_cast<uint32_t*>(image_out.data.data());
  for (uint32_t y = 0; y < image_out.height; ++y) {
    uint32_t* dest_row = &image_out_pixels[size_t(image_out.width) * y];
    const uint32_t* source_row = reinterpret_cast<const uint32_t*>(
        reinterpret_cast<const uint8_t*>(mapping) + copy_dest.PlacedFootprint.Offset +
        size_t(copy_dest.PlacedFootprint.Footprint.RowPitch) * y);
    for (uint32_t x = 0; x < image_out.width; ++x) {
      dest_row[x] = Packed10bpcRGBTo8bpcBytes(source_row[x]);
    }
  }
  // Unmapping will be done implicitly when the resource goes out of scope and
  // gets destroyed.
  return true;
}


D3D12Presenter::~D3D12Presenter() {
#if REX_PLATFORM_XBOX_UWP
  if (guest_output_preparation_worker_.joinable()) {
    guest_output_preparation_worker_.request_stop();
    guest_output_preparation_worker_.join();
  }
#endif
  paint_context_.AwaitSwapChainUsageCompletion();
  guest_output_resource_refresher_submission_tracker_.Shutdown();
  ui_submission_tracker_.Shutdown();
}

gpu::Surface::TypeFlags D3D12Presenter::GetSupportedSurfaceTypes() const {
  gpu::Surface::TypeFlags types = 0;
#if REX_PLATFORM_XBOX_UWP
  types |= gpu::Surface::kTypeFlagCoreWindow;
#elif WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP | WINAPI_PARTITION_GAMES)
  types |= gpu::Surface::kTypeFlagWin32HWND;
#endif
  return types;
}

Presenter::SurfacePaintConnectResult
D3D12Presenter::ConnectOrReconnectPaintingToSurfaceFromUIThread(gpu::Surface& new_surface,
                                                                u32 new_surface_width,
                                                                u32 new_surface_height,
                                                                bool was_paintable,
                                                                bool& is_vsync_implicit_out) {
  u32 new_swap_chain_width =
      std::min(new_surface_width, static_cast<u32>(D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION));
  u32 new_swap_chain_height =
      std::min(new_surface_height, static_cast<u32>(D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION));

  u32 buffer_count = PaintContext::kMaxSwapChainBufferCount;
#if REX_PLATFORM_XBOX_UWP
  // Three 1440p CoreWindow buffers on Series S can stall the direct queue
  // even during UI-only paints. Keep all three paint allocators in rotation.
  GAMING_DEVICE_MODEL_INFORMATION model{};
  if (new_swap_chain_height > 1080 && SUCCEEDED(GetGamingDeviceModelInformation(&model)) &&
      model.deviceId == GAMING_DEVICE_DEVICE_ID_XBOX_SERIES_S) {
    buffer_count = 2;
  }
#endif

  if (paint_context_.swap_chain) {
    if (was_paintable && paint_context_.swap_chain_width == new_swap_chain_width &&
        paint_context_.swap_chain_height == new_swap_chain_height) {
      is_vsync_implicit_out = IsVsyncImplicit(
          ChoosePresentSync(GetPaintConnectionVsync(), paint_context_.swap_chain_allows_tearing));
      return SurfacePaintConnectResult::kSuccessUnchanged;
    }
    paint_context_.AwaitSwapChainUsageCompletion();
    // ResizeBuffers cannot toggle the tearing flag, so reuse the value from swap chain creation.
    for (Microsoft::WRL::ComPtr<ID3D12Resource>& swap_chain_buffer_ref :
         paint_context_.swap_chain_buffers) {
      swap_chain_buffer_ref.Reset();
    }
    bool swap_chain_resized = SUCCEEDED(paint_context_.swap_chain->ResizeBuffers(
        buffer_count, static_cast<UINT>(new_swap_chain_width), static_cast<UINT>(new_swap_chain_height),
        DXGI_FORMAT_UNKNOWN,
        paint_context_.swap_chain_allows_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0));
    if (swap_chain_resized) {
      for (u32 i = 0; i < buffer_count; ++i) {
        if (FAILED(paint_context_.swap_chain->GetBuffer(
                i, IID_PPV_ARGS(&paint_context_.swap_chain_buffers[i])))) {
          swap_chain_resized = false;
          break;
        }
      }
      if (swap_chain_resized) {
        paint_context_.swap_chain_width = new_swap_chain_width;
        paint_context_.swap_chain_height = new_swap_chain_height;
      }
    }
    if (!swap_chain_resized) {
      REXUI_ERROR("D3D12Presenter: Failed to resize a swap chain");
      paint_context_.DestroySwapChain();
    }
  }

  if (!paint_context_.swap_chain) {
    gpu::Surface::TypeIndex surface_type = new_surface.GetType();
    DXGI_SWAP_CHAIN_DESC1 swap_chain_desc;
    swap_chain_desc.Width = static_cast<UINT>(new_swap_chain_width);
    swap_chain_desc.Height = static_cast<UINT>(new_swap_chain_height);
    swap_chain_desc.Format = kSwapChainFormat;
    swap_chain_desc.Stereo = FALSE;
    swap_chain_desc.SampleDesc.Count = 1;
    swap_chain_desc.SampleDesc.Quality = 0;
    swap_chain_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_chain_desc.BufferCount = buffer_count;
    // DXGI_SCALING_STRETCH makes content shake while resizing, so stretch only when needed.
    swap_chain_desc.Scaling =
        (new_swap_chain_width == new_surface_width && new_swap_chain_height == new_surface_height)
            ? DXGI_SCALING_NONE
            : DXGI_SCALING_STRETCH;
    swap_chain_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swap_chain_desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    swap_chain_desc.Flags = 0;
    if (provider_.GetSettings().allow_tearing.Get() && dxgi_supports_tearing_) {
      swap_chain_desc.Flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    }
    IDXGIFactory2* dxgi_factory = provider_.GetDXGIFactory();
    ID3D12CommandQueue* paint_queue = GetPaintQueue();
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_chain_1;
    switch (surface_type) {
#if REX_PLATFORM_XBOX_UWP
      case gpu::Surface::kTypeIndexCoreWindow: {
        auto* core_window = static_cast<IUnknown*>(
            static_cast<const gpu::NativeSurface&>(new_surface).GetCoreWindow());
        if (!core_window) {
          return SurfacePaintConnectResult::kFailureSurfaceUnusable;
        }
        swap_chain_desc.Scaling = DXGI_SCALING_STRETCH;
        const HRESULT result = dxgi_factory->CreateSwapChainForCoreWindow(
            paint_queue, core_window, &swap_chain_desc, nullptr, &swap_chain_1);
        if (FAILED(result)) {
          REXUI_FAIL(SurfacePaintConnectResult::kFailure,
                     "D3D12Presenter: Failed to create a CoreWindow swap chain: 0x{:08X}",
                     static_cast<u32>(result));
        }
      } break;
#elif WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP | WINAPI_PARTITION_GAMES)
      case gpu::Surface::kTypeIndexWin32HWND: {
        HWND surface_hwnd =
            static_cast<HWND>(static_cast<const gpu::NativeSurface&>(new_surface).GetHWND());
        if (FAILED(dxgi_factory->CreateSwapChainForHwnd(
                paint_queue, surface_hwnd, &swap_chain_desc, nullptr, nullptr, &swap_chain_1))) {
          REXUI_FAIL(SurfacePaintConnectResult::kFailure,
                     "D3D12Presenter: Failed to create a swap chain for the HWND");
        }
        // DXGI fullscreen does not support ALLOW_TEARING, so disable Alt+Enter handling.
        dxgi_factory->MakeWindowAssociation(surface_hwnd, DXGI_MWA_NO_ALT_ENTER);
      } break;
#endif
      default:
        REX_UNHANDLED_CASE(surface_type);
        REXUI_FAIL(SurfacePaintConnectResult::kFailureSurfaceUnusable,
                   "D3D12Presenter: Tried to create a swap chain for an unsupported "
                   "ReXGlue surface type");
    }
    if (FAILED(swap_chain_1->QueryInterface(IID_PPV_ARGS(&paint_context_.swap_chain)))) {
      REXUI_FAIL(SurfacePaintConnectResult::kFailure,
                 "D3D12Presenter: Failed to get version 3 of the swap chain "
                 "interface");
    }
    // Any failure from here on must call DestroySwapChain before returning.
    paint_context_.swap_chain_width = new_swap_chain_width;
    paint_context_.swap_chain_height = new_swap_chain_height;
    paint_context_.swap_chain_allows_tearing =
        (swap_chain_desc.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;
    for (u32 i = 0; i < buffer_count; ++i) {
      if (FAILED(paint_context_.swap_chain->GetBuffer(
              i, IID_PPV_ARGS(&paint_context_.swap_chain_buffers[i])))) {
        REXUI_ERROR("D3D12Presenter: Failed to get buffer {} of a {}-buffer swap chain", i,
                    buffer_count);
        paint_context_.DestroySwapChain();
        return SurfacePaintConnectResult::kFailure;
      }
    }
  }

  ID3D12Device* device = provider_.GetDevice();

  D3D12_CPU_DESCRIPTOR_HANDLE rtv_heap_start =
      paint_context_.rtv_heap->GetCPUDescriptorHandleForHeapStart();
  D3D12_RENDER_TARGET_VIEW_DESC rtv_desc;
  rtv_desc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
  rtv_desc.Texture2D.MipSlice = 0;
  rtv_desc.Texture2D.PlaneSlice = 0;
#if REX_PLATFORM_XBOX_UWP
  REXUI_INFO("Xbox D3D12 swap chain: {}x{} buffers={}", new_swap_chain_width, new_swap_chain_height,
             buffer_count);
#endif
  for (u32 i = 0; i < buffer_count; ++i) {
    ID3D12Resource* swap_chain_buffer = paint_context_.swap_chain_buffers[i].Get();
    if (provider_.GetSettings().device_lost_diagnostics.Get()) {
      swap_chain_buffer->SetName((L"ReX swapchain buffer " + std::to_wstring(i)).c_str());
    }
    rtv_desc.Format = kSwapChainFormat;
    device->CreateRenderTargetView(
        swap_chain_buffer, &rtv_desc,
        provider_.OffsetRTVDescriptor(rtv_heap_start, PaintContext::kRTVIndexSwapChainBuffer0 + i));
  }

  is_vsync_implicit_out = IsVsyncImplicit(
      ChoosePresentSync(GetPaintConnectionVsync(), paint_context_.swap_chain_allows_tearing));
  return SurfacePaintConnectResult::kSuccess;
}

void D3D12Presenter::DriverDisconnectPaintingFromSurface() {
  paint_context_.DestroySwapChain();
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3D12Presenter::CreateGuestOutputTexture(
    u32 width, u32 height) const {
  D3D12_RESOURCE_DESC desc = {};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = width;
  desc.Height = height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = kGuestOutputFormat;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  Microsoft::WRL::ComPtr<ID3D12Resource> texture;
  if (FAILED(provider_.GetDevice()->CreateCommittedResource(
          &objects::kHeapPropertiesDefault, provider_.GetHeapFlagCreateNotZeroed(), &desc,
          kGuestOutputInternalState, nullptr, IID_PPV_ARGS(&texture)))) {
    return {};
  }
  return texture;
}

#if REX_PLATFORM_XBOX_UWP
void D3D12Presenter::RequestGuestOutputPreparation(const GuestOutputPreparation& request) {
  if (!guest_output_preparation_worker_.joinable()) return;
  {
    std::lock_guard lock(guest_output_preparation_mutex_);
    requested_guest_output_extent_ = {request.width, request.height};
    output_preparation_request_ = request;
    output_preparation_state_ = request.width && request.height
        ? GuestOutputPreparationState::kPending : GuestOutputPreparationState::kUnavailable;
    output_preparation_claimed_ = false;
    attachment_plan_ready_ = !request.guest_width;
    attachment_plan_count_ = 0;
    ++guest_output_preparation_revision_;
    attachment_plan_pending_.store(!attachment_plan_ready_, std::memory_order_release);
  }
  guest_output_preparation_changed_.notify_one();
}

GuestOutputPreparationState D3D12Presenter::ClaimGuestOutputPreparation(bool claim) {
  std::lock_guard lock(guest_output_preparation_mutex_);
  if (claim) output_preparation_claimed_ = output_preparation_state_ == GuestOutputPreparationState::kReady;
  return output_preparation_state_;
}

std::optional<std::pair<u64, GuestOutputPreparation>> D3D12Presenter::ReadPendingAttachmentPreparation() {
  if (!attachment_plan_pending_.load(std::memory_order_acquire)) return std::nullopt;
  std::lock_guard lock(guest_output_preparation_mutex_);
  if (output_preparation_state_ != GuestOutputPreparationState::kPending || attachment_plan_ready_)
    return std::nullopt;
  return std::pair{guest_output_preparation_revision_, output_preparation_request_};
}

void D3D12Presenter::SubmitAttachmentPreparation(u64 revision, std::span<const ResizeAttachment> specs) {
  {
    std::lock_guard lock(guest_output_preparation_mutex_);
    if (revision != guest_output_preparation_revision_ || attachment_plan_ready_) return;
    REX_ASSERT(specs.size() <= attachment_plan_.size());
    attachment_plan_count_ = specs.size();
    std::copy(specs.begin(), specs.end(), attachment_plan_.begin());
    attachment_plan_ready_ = true;
    attachment_plan_pending_.store(false, std::memory_order_release);
  }
  guest_output_preparation_changed_.notify_one();
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3D12Presenter::TakePreparedResizeAttachment(
    const D3D12_RESOURCE_DESC& desc, const D3D12_CLEAR_VALUE& clear) {
  std::unique_lock lock(guest_output_preparation_mutex_);
  if (!output_preparation_claimed_ || prepared_attachment_revision_ != guest_output_preparation_revision_)
    return {};
  for (auto& prepared : prepared_attachments_) {
    if (!prepared.texture) continue;
    const auto& candidate = prepared.spec.desc;
    // Both descriptions are produced by the same attachment allocator. Keep
    // exact dimensions and formats so the output merger sees identical views.
    if (candidate.Width == desc.Width && candidate.Height == desc.Height &&
        candidate.Format == desc.Format && candidate.Flags == desc.Flags &&
        candidate.SampleDesc.Count == desc.SampleDesc.Count && prepared.spec.clear.Format == clear.Format) {
      return std::move(prepared.texture);
    }
  }
  const bool planned = output_preparation_request_.guest_width != 0;
  lock.unlock();
  if (planned) {
    REXUI_INFO("Xbox D3D12 resize attachment requires first-use allocation: {}x{} samples={} format={}",
               desc.Width, desc.Height, desc.SampleDesc.Count, static_cast<u32>(desc.Format));
  }
  return {};
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3D12Presenter::TakePreparedGuestOutput(
    u32 width, u32 height) {
  std::lock_guard lock(guest_output_preparation_mutex_);
  const std::pair extent{width, height};
  if (!output_preparation_claimed_ || requested_guest_output_extent_ != extent ||
      prepared_guest_output_extent_ != extent) {
    return {};
  }
  for (auto& texture : prepared_guest_output_) {
    if (texture) return std::move(texture);
  }
  return {};
}

void D3D12Presenter::PrepareGuestOutput(std::stop_token stop) {
  u64 revision = 0;
  std::unique_lock lock(guest_output_preparation_mutex_);
  const auto request_changed = [&] { return guest_output_preparation_revision_ != revision; };
  while (guest_output_preparation_changed_.wait(lock, stop, [&] {
    return request_changed() && attachment_plan_ready_;
  })) {
    if (stop.stop_requested()) break;
    revision = guest_output_preparation_revision_;
    const auto extent = requested_guest_output_extent_;
    if (!extent.first || !extent.second) continue;
    const auto plan = attachment_plan_;
    const auto plan_count = attachment_plan_count_;
    const u64 attachment_budget = output_preparation_request_.attachment_budget_bytes;
    lock.unlock();
    const auto still_requested = [&] {
      std::lock_guard state_lock(guest_output_preparation_mutex_);
      return !stop.stop_requested() && !request_changed();
    };
    decltype(prepared_guest_output_) textures;
    decltype(prepared_attachments_) attachments{};
    size_t outputs_ready = 0;
    size_t attachments_ready = 0;
    bool ready = false;
    bool over_budget = false;
    u64 attachment_bytes = 0;
    try {
      auto* device = provider_.GetDevice();
      // Validate the whole plan before committing resources. An over-budget
      // attachment at the end would otherwise discard every prior allocation.
      for (size_t i = 0; i < plan_count; ++i) {
        const u64 bytes = device->GetResourceAllocationInfo(0, 1, &plan[i].desc).SizeInBytes;
        if (bytes > UINT64_MAX - attachment_bytes) {
          attachment_bytes = UINT64_MAX;
          break;
        }
        attachment_bytes += bytes;
      }
      over_budget = attachment_bytes > attachment_budget;
      if (!over_budget) {
        for (auto& texture : textures) {
          if (!still_requested()) break;
          texture = CreateGuestOutputTexture(extent.first, extent.second);
          if (!texture) break;
          ++outputs_ready;
        }
      }
      if (outputs_ready == textures.size()) {
        for (size_t i = 0; i < plan_count && still_requested(); ++i) {
          const auto& spec = plan[i];
          auto& attachment = attachments[i];
          if (FAILED(device->CreateCommittedResource(&objects::kHeapPropertiesDefault,
                  D3D12_HEAP_FLAG_NONE, &spec.desc, spec.initial_state, &spec.clear,
                  IID_PPV_ARGS(&attachment.texture)))) break;
          attachment.spec = spec;
          ++attachments_ready;
        }
        ready = attachments_ready == plan_count;
      }
    } catch (...) {
      REXUI_WARN("Xbox D3D12 resize preparation allocation threw for {}x{}", extent.first, extent.second);
    }
    lock.lock();
    if (!request_changed() && !stop.stop_requested()) {
      output_preparation_state_ = ready ? GuestOutputPreparationState::kReady
                                        : GuestOutputPreparationState::kFailed;
      if (ready) {
        prepared_guest_output_.swap(textures);
        prepared_guest_output_extent_ = extent;
        prepared_attachments_.swap(attachments);
        prepared_attachment_revision_ = revision;
      }
      lock.unlock();
      REXUI_INFO("Xbox D3D12 resize preflight: {}x{} output={}/{} attachments={}/{} status={}{} "
                 "attachment_bytes={} budget_bytes={}",
                 extent.first, extent.second, outputs_ready, kGuestOutputMailboxSize, attachments_ready,
                 plan_count, ready ? "ready" : "failed", over_budget ? " reason=budget" : "",
                 attachment_bytes, attachment_budget);
      lock.lock();
      if (ready) {
        // Release any unclaimed resources after the new frames have had time
        // to take them, or as soon as the request is cancelled or replaced.
        guest_output_preparation_changed_.wait_for(lock, stop, std::chrono::seconds(1),
                                                  request_changed);
        prepared_guest_output_.swap(textures);
        prepared_guest_output_extent_ = {};
        prepared_attachments_.swap(attachments);
        prepared_attachment_revision_ = 0;
        if (!request_changed()) output_preparation_state_ = GuestOutputPreparationState::kUnavailable;
      }
    }
    lock.unlock();
    textures = {};
    attachments = {};
    lock.lock();
  }
}
#endif

bool D3D12Presenter::DriverRefreshGuestOutput(
    u32 mailbox_index, u32 frontbuffer_width, u32 frontbuffer_height,
    rex::MoveOnlyFunction<bool(GuestOutputRefreshContext& context)> refresher,
    bool& is_8bpc_out_ref) {
  REX_ASSERT(frontbuffer_width != 0);
  REX_ASSERT(frontbuffer_height != 0);
  auto& guest_output_resource_ref = guest_output_resources_[mailbox_index];
  auto retirement = retired_guest_output_resources_.end();
  bool needs_resource = !guest_output_resource_ref.second;
  if (guest_output_resource_ref.second) {
    const auto desc = guest_output_resource_ref.second->GetDesc();
    needs_resource = desc.Width != frontbuffer_width || desc.Height != frontbuffer_height;
  }
  const bool replacing = needs_resource && guest_output_resource_ref.second;
  const bool has_retired = std::any_of(retired_guest_output_resources_.begin(),
                                       retired_guest_output_resources_.end(),
                                       [](const auto& entry) { return bool(entry.second); });
  const UINT64 completed = replacing || has_retired
      ? guest_output_resource_refresher_submission_tracker_.GetCompletedSubmission() : 0;
  if (has_retired) {
    for (auto& retired : retired_guest_output_resources_) {
      if (retired.second && retired.first <= completed) retired = {};
    }
  }
  if (replacing) {
    if (guest_output_resource_ref.first <= completed) {
      guest_output_resource_ref = {};
    } else {
      retirement = std::find_if(retired_guest_output_resources_.begin(),
                                retired_guest_output_resources_.end(),
                                [](const auto& entry) { return !entry.second; });
      // Leave the mailbox intact if the GPU is still using a full set of
      // retired textures. The following refresh polls the fence again.
      if (retirement == retired_guest_output_resources_.end()) {
        REXUI_WARN("D3D12Presenter: guest output resize waiting for retirement");
        return false;
      }
    }
  }
  if (needs_resource) {
    Microsoft::WRL::ComPtr<ID3D12Resource> replacement;
#if REX_PLATFORM_XBOX_UWP
    replacement = TakePreparedGuestOutput(frontbuffer_width, frontbuffer_height);
    if (replacement) {
      REXUI_INFO("Xbox D3D12 guest output reused preparation: {}x{}", frontbuffer_width,
                 frontbuffer_height);
    }
#endif
    if (!replacement) {
      replacement = CreateGuestOutputTexture(frontbuffer_width, frontbuffer_height);
    }
    if (!replacement) {
      REXUI_FAIL(false, "D3D12Presenter: Failed to create the guest output {}x{} texture",
                 frontbuffer_width, frontbuffer_height);
    }
    if (retirement != retired_guest_output_resources_.end())
      *retirement = std::move(guest_output_resource_ref);
    guest_output_resource_ref.second = std::move(replacement);
    if (isolated_paint_queue_) {
      guest_output_paint_submissions_[mailbox_index].store(0, std::memory_order_release);
    }
  } else if (isolated_paint_queue_ &&
             FAILED(paint_context_.paint_submission_tracker.EnqueueWait(
                 provider_.GetDirectQueue(),
                 guest_output_paint_submissions_[mailbox_index].load(std::memory_order_acquire)))) {
    return false;
  }
  D3D12GuestOutputRefreshContext context(is_8bpc_out_ref, guest_output_resource_ref.second.Get());
  bool refresher_succeeded = refresher(context);
  // The refresher may submit commands referencing the resource even when it returns false.
  guest_output_resource_ref.first =
      guest_output_resource_refresher_submission_tracker_.GetCurrentSubmission();
  const bool refresh_signaled = guest_output_resource_refresher_submission_tracker_.NextSubmission();
  return refresher_succeeded && (refresh_signaled || !isolated_paint_queue_);
}

void D3D12Presenter::PaintContext::DestroySwapChain() {
  if (!swap_chain) {
    return;
  }
  AwaitSwapChainUsageCompletion();
  for (Microsoft::WRL::ComPtr<ID3D12Resource>& swap_chain_buffer_ref : swap_chain_buffers) {
    swap_chain_buffer_ref.Reset();
  }
  swap_chain.Reset();
  swap_chain_allows_tearing = false;
  swap_chain_blocking_present_only = false;
  swap_chain_height = 0;
  swap_chain_width = 0;
}

Presenter::PaintResult D3D12Presenter::DriverPaintAndPresent(bool execute_ui_drawers) {
#if REX_PLATFORM_XBOX_UWP
  constexpr bool check_paint_errors = true;
#else
  const bool check_paint_errors = bool(isolated_paint_queue_);
#endif
  ID3D12Device* device = provider_.GetDevice();
  const auto fail_paint = [this](const char* operation, HRESULT result, HRESULT removal_reason) {
    REXUI_ERROR("D3D12Presenter: {} failed: HRESULT=0x{:08X}, device removal reason=0x{:08X}",
                operation, static_cast<u32>(result), static_cast<u32>(removal_reason));
    provider_.LogDeviceRemovalDiagnostics(removal_reason);
    return removal_reason == DXGI_ERROR_DEVICE_REMOVED ||
                   (SUCCEEDED(removal_reason) && result == DXGI_ERROR_DEVICE_REMOVED)
               ? PaintResult::kGPULostExternally
               : PaintResult::kGPULostResponsible;
  };

  UINT64 current_paint_submission = paint_context_.paint_submission_tracker.GetCurrentSubmission();
  UINT64 command_allocator_count = static_cast<UINT64>(paint_context_.command_allocators.size());
  if (current_paint_submission >= command_allocator_count) {
    const bool allocator_ready = paint_context_.paint_submission_tracker.AwaitSubmissionCompletion(
        current_paint_submission - command_allocator_count);
    if (check_paint_errors && !allocator_ready) {
      return fail_paint("waiting for the paint allocator fence", E_FAIL,
                        device->GetDeviceRemovedReason());
    }
  }
  ID3D12CommandAllocator* command_allocator =
      paint_context_.command_allocators[current_paint_submission % command_allocator_count].Get();
  if (const HRESULT result = command_allocator->Reset(); check_paint_errors && FAILED(result)) {
    return fail_paint("resetting the paint command allocator", result,
                      device->GetDeviceRemovedReason());
  }
  ID3D12GraphicsCommandList* command_list = paint_context_.command_list.Get();
  if (const HRESULT result = command_list->Reset(command_allocator, nullptr);
      check_paint_errors && FAILED(result)) {
    return fail_paint("resetting the paint command list", result, device->GetDeviceRemovedReason());
  }

  D3D12_CPU_DESCRIPTOR_HANDLE rtv_heap_start =
      paint_context_.rtv_heap->GetCPUDescriptorHandleForHeapStart();
  UINT back_buffer_index = paint_context_.swap_chain->GetCurrentBackBufferIndex();
  D3D12_CPU_DESCRIPTOR_HANDLE back_buffer_rtv = provider_.OffsetRTVDescriptor(
      rtv_heap_start, PaintContext::kRTVIndexSwapChainBuffer0 + back_buffer_index);
  ID3D12Resource* back_buffer = paint_context_.swap_chain_buffers[back_buffer_index].Get();
  bool back_buffer_acquired = false;
  bool back_buffer_bound = false;
  bool back_buffer_clear_needed = true;
  constexpr f32 kBackBufferClearColor[] = {0.0f, 0.0f, 0.0f, 1.0f};

  GuestOutputProperties guest_output_properties;
  GuestOutputPaintConfig guest_output_paint_config;
  Microsoft::WRL::ComPtr<ID3D12Resource> guest_output_resource;
  u32 guest_output_mailbox_index;
  auto guest_output_consumer_lock = ConsumeGuestOutput(
      guest_output_mailbox_index, &guest_output_properties, &guest_output_paint_config);
  if (guest_output_mailbox_index != UINT32_MAX) {
    guest_output_resource = guest_output_resources_[guest_output_mailbox_index].second;
  }
  if (!isolated_paint_queue_) {
    guest_output_consumer_lock.unlock();
  }
  bool samples_guest_output = false;

  if (provider_.GetSettings().device_lost_diagnostics.Get() && current_paint_submission < 32) {
    REXUI_INFO("gpu_fault: paint submission={} allocator={} backbuffer={} swap={}x{} overlays={} guest={}",
                current_paint_submission, current_paint_submission % command_allocator_count,
                back_buffer_index, paint_context_.swap_chain_width, paint_context_.swap_chain_height,
                execute_ui_drawers, guest_output_resource != nullptr);
  }
  if (guest_output_resource) {
    GuestOutputPaintFlow guest_output_flow = GetGuestOutputPaintFlow(
        guest_output_properties, paint_context_.swap_chain_width, paint_context_.swap_chain_height,
        D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION, D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION,
        guest_output_paint_config);

    if (guest_output_flow.has_effect &&
        !guest_output_paint_pipelines_[static_cast<size_t>(guest_output_flow.effect)]) {
      guest_output_flow.has_effect = false;
    }

    if (guest_output_flow.has_effect) {
      samples_guest_output = true;
      ID3D12DescriptorHeap* view_heap = paint_context_.view_heap.Get();
      D3D12_CPU_DESCRIPTOR_HANDLE view_heap_cpu_start =
          view_heap->GetCPUDescriptorHandleForHeapStart();

      size_t guest_output_resource_paint_ref_index = SIZE_MAX;
      size_t guest_output_resource_paint_ref_new_index = SIZE_MAX;
      for (size_t i = 0; i < paint_context_.guest_output_resource_paint_refs.size(); ++i) {
        const std::pair<UINT64, Microsoft::WRL::ComPtr<ID3D12Resource>>&
            guest_output_resource_paint_ref = paint_context_.guest_output_resource_paint_refs[i];
        if (guest_output_resource_paint_ref.second == guest_output_resource) {
          guest_output_resource_paint_ref_index = i;
          break;
        }
        if (guest_output_resource_paint_ref_new_index == SIZE_MAX &&
            (!guest_output_resource_paint_ref.second || !guest_output_resource_paint_ref.first)) {
          guest_output_resource_paint_ref_new_index = i;
        }
      }
      if (guest_output_resource_paint_ref_index == SIZE_MAX) {
        if (guest_output_resource_paint_ref_new_index == SIZE_MAX) {
          guest_output_resource_paint_ref_new_index = 0;
          for (size_t i = 1; i < paint_context_.guest_output_resource_paint_refs.size(); ++i) {
            if (paint_context_.guest_output_resource_paint_refs[i].first <
                paint_context_
                    .guest_output_resource_paint_refs[guest_output_resource_paint_ref_new_index]
                    .first) {
              guest_output_resource_paint_ref_new_index = i;
            }
          }
          const bool resource_ready = paint_context_.paint_submission_tracker.AwaitSubmissionCompletion(
              paint_context_
                  .guest_output_resource_paint_refs[guest_output_resource_paint_ref_new_index]
                  .first);
          if (check_paint_errors && !resource_ready) {
            return fail_paint("waiting for the guest output descriptor", E_FAIL,
                              device->GetDeviceRemovedReason());
          }
        }
        guest_output_resource_paint_ref_index = guest_output_resource_paint_ref_new_index;
        paint_context_.guest_output_resource_paint_refs[guest_output_resource_paint_ref_index] =
            std::make_pair(static_cast<UINT64>(0), guest_output_resource);
        D3D12_SHADER_RESOURCE_VIEW_DESC guest_output_resource_srv_desc;
        guest_output_resource_srv_desc.Format = kGuestOutputFormat;
        guest_output_resource_srv_desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        guest_output_resource_srv_desc.Shader4ComponentMapping =
            D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        guest_output_resource_srv_desc.Texture2D.MostDetailedMip = 0;
        guest_output_resource_srv_desc.Texture2D.MipLevels = 1;
        guest_output_resource_srv_desc.Texture2D.PlaneSlice = 0;
        guest_output_resource_srv_desc.Texture2D.ResourceMinLODClamp = 0.0f;
        device->CreateShaderResourceView(
            guest_output_resource.Get(), &guest_output_resource_srv_desc,
            provider_.OffsetViewDescriptor(
                view_heap_cpu_start, PaintContext::kViewIndexGuestOutput0SRV +
                                         static_cast<u32>(guest_output_resource_paint_ref_index)));
      }

      paint_context_.guest_output_resource_paint_refs[guest_output_resource_paint_ref_index].first =
          current_paint_submission;

      command_list->SetDescriptorHeaps(1, &view_heap);

      D3D12_GPU_DESCRIPTOR_HANDLE view_heap_gpu_start =
          view_heap->GetGPUDescriptorHandleForHeapStart();

      GuestOutputPaintEffect effect = guest_output_flow.effect;

      if (!back_buffer_acquired) {
        D3D12_RESOURCE_BARRIER barrier_present_to_rtv;
        barrier_present_to_rtv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier_present_to_rtv.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        barrier_present_to_rtv.Transition.pResource = back_buffer;
        barrier_present_to_rtv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier_present_to_rtv.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier_present_to_rtv.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        command_list->ResourceBarrier(1, &barrier_present_to_rtv);
        back_buffer_acquired = true;
      }
      if (!back_buffer_bound) {
        command_list->OMSetRenderTargets(1, &back_buffer_rtv, TRUE, nullptr);
        back_buffer_bound = true;
      }

      D3D12_RESOURCE_DESC back_buffer_desc = back_buffer->GetDesc();
      D3D12_VIEWPORT viewport;
      viewport.TopLeftX = 0.0f;
      viewport.TopLeftY = 0.0f;
      viewport.Width = static_cast<f32>(back_buffer_desc.Width);
      viewport.Height = static_cast<f32>(back_buffer_desc.Height);
      viewport.MinDepth = 0.0f;
      viewport.MaxDepth = 1.0f;
      command_list->RSSetViewports(1, &viewport);
      D3D12_RECT scissor;
      scissor.left = 0;
      scissor.top = 0;
      scissor.right = static_cast<LONG>(back_buffer_desc.Width);
      scissor.bottom = static_cast<LONG>(back_buffer_desc.Height);
      command_list->RSSetScissorRects(1, &scissor);

      command_list->SetPipelineState(
          guest_output_paint_pipelines_[static_cast<size_t>(effect)].Get());
      GuestOutputPaintRootSignatureIndex guest_output_paint_root_signature_index =
          GetGuestOutputPaintRootSignatureIndex(effect);
      command_list->SetGraphicsRootSignature(
          guest_output_paint_root_signatures_[static_cast<size_t>(
                                                  guest_output_paint_root_signature_index)]
              .Get());

      UINT effect_src_view_index = static_cast<UINT>(PaintContext::kViewIndexGuestOutput0SRV +
                                                     guest_output_resource_paint_ref_index);
      command_list->SetGraphicsRootDescriptorTable(
          static_cast<UINT>(GuestOutputPaintRootParameter::kSource),
          provider_.OffsetViewDescriptor(view_heap_gpu_start, effect_src_view_index));

      GuestOutputPaintRectangleConstants effect_rect_constants;
      f32 effect_x_to_ndc = 2.0f / viewport.Width;
      f32 effect_y_to_ndc = 2.0f / viewport.Height;
      effect_rect_constants.x =
          -1.0f + static_cast<f32>(guest_output_flow.output_x) * effect_x_to_ndc;
      effect_rect_constants.y =
          1.0f - static_cast<f32>(guest_output_flow.output_y) * effect_y_to_ndc;
      effect_rect_constants.width =
          static_cast<f32>(guest_output_flow.effect_output_size.first) * effect_x_to_ndc;
      effect_rect_constants.height =
          -static_cast<f32>(guest_output_flow.effect_output_size.second) * effect_y_to_ndc;
      command_list->SetGraphicsRoot32BitConstants(
          static_cast<UINT>(GuestOutputPaintRootParameter::kRectangle),
          sizeof(effect_rect_constants) / sizeof(u32), &effect_rect_constants, 0);

      UINT effect_constants_size = 0;
      union {
        BilinearConstants bilinear;
      } effect_constants;
      switch (guest_output_paint_root_signature_index) {
        case kGuestOutputPaintRootSignatureIndexBilinear: {
          effect_constants_size = sizeof(effect_constants.bilinear);
          effect_constants.bilinear.Initialize(guest_output_flow);
        } break;
        default:
          break;
      }
      if (effect_constants_size) {
        command_list->SetGraphicsRoot32BitConstants(
            static_cast<UINT>(GuestOutputPaintRootParameter::kEffectConstants),
            effect_constants_size / sizeof(u32), &effect_constants, 0);
      }

      command_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      command_list->DrawInstanced(4, 1, 0, 0);

      if (guest_output_flow.letterbox_clear_rectangle_count) {
        D3D12_RECT letterbox_clear_d3d12_rectangles[GuestOutputPaintFlow::kMaxClearRectangles];
        for (size_t i = 0; i < guest_output_flow.letterbox_clear_rectangle_count; ++i) {
          D3D12_RECT& letterbox_clear_d3d12_rectangle = letterbox_clear_d3d12_rectangles[i];
          const GuestOutputPaintFlow::ClearRectangle& letterbox_clear_rectangle =
              guest_output_flow.letterbox_clear_rectangles[i];
          letterbox_clear_d3d12_rectangle.left = static_cast<LONG>(letterbox_clear_rectangle.x);
          letterbox_clear_d3d12_rectangle.top = static_cast<LONG>(letterbox_clear_rectangle.y);
          letterbox_clear_d3d12_rectangle.right =
              static_cast<LONG>(letterbox_clear_rectangle.x) +
              static_cast<LONG>(letterbox_clear_rectangle.width);
          letterbox_clear_d3d12_rectangle.bottom =
              static_cast<LONG>(letterbox_clear_rectangle.y) +
              static_cast<LONG>(letterbox_clear_rectangle.height);
        }
        command_list->ClearRenderTargetView(
            back_buffer_rtv, kBackBufferClearColor,
            static_cast<UINT>(guest_output_flow.letterbox_clear_rectangle_count),
            letterbox_clear_d3d12_rectangles);
      }
      back_buffer_clear_needed = false;
    }
  }

  // Read the completed submission after the guest output waits above so it is current.
  UINT64 completed_paint_submission =
      paint_context_.paint_submission_tracker.GetCompletedSubmission();
  for (std::pair<UINT64, Microsoft::WRL::ComPtr<ID3D12Resource>>& guest_output_resource_paint_ref :
       paint_context_.guest_output_resource_paint_refs) {
    if (!guest_output_resource_paint_ref.second ||
        guest_output_resource_paint_ref.second == guest_output_resource) {
      continue;
    }
    if (completed_paint_submission >= guest_output_resource_paint_ref.first) {
      guest_output_resource_paint_ref.second.Reset();
    }
  }

  if (!back_buffer_acquired) {
    D3D12_RESOURCE_BARRIER barrier_present_to_rtv;
    barrier_present_to_rtv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier_present_to_rtv.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier_present_to_rtv.Transition.pResource = back_buffer;
    barrier_present_to_rtv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier_present_to_rtv.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier_present_to_rtv.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    command_list->ResourceBarrier(1, &barrier_present_to_rtv);
    back_buffer_acquired = true;
  }

  if (back_buffer_clear_needed) {
    command_list->ClearRenderTargetView(back_buffer_rtv, kBackBufferClearColor, 0, nullptr);
    back_buffer_clear_needed = false;
  }

  if (execute_ui_drawers) {
    if (!back_buffer_bound) {
      command_list->OMSetRenderTargets(1, &back_buffer_rtv, TRUE, nullptr);
      back_buffer_bound = true;
    }
    D3D12OverlayDrawContext ui_draw_context(*this, paint_context_.swap_chain_width,
                                            paint_context_.swap_chain_height, command_list,
                                            ui_submission_tracker_.GetCurrentSubmission(),
                                            ui_submission_tracker_.GetCompletedSubmission());
    ExecuteOverlayLayersFromUIThread(ui_draw_context);
  }

  D3D12_RESOURCE_BARRIER barrier_rtv_to_present;
  barrier_rtv_to_present.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier_rtv_to_present.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier_rtv_to_present.Transition.pResource = back_buffer;
  barrier_rtv_to_present.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier_rtv_to_present.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
  barrier_rtv_to_present.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
  command_list->ResourceBarrier(1, &barrier_rtv_to_present);

  if (const HRESULT result = command_list->Close(); check_paint_errors && FAILED(result)) {
    return fail_paint("closing the paint command list", result, device->GetDeviceRemovedReason());
  }
  ID3D12CommandList* execute_command_list = command_list;
  ID3D12CommandQueue* paint_queue = GetPaintQueue();
  if (isolated_paint_queue_ && samples_guest_output) {
    const HRESULT result = guest_output_resource_refresher_submission_tracker_.EnqueueWait(
        paint_queue, guest_output_resources_[guest_output_mailbox_index].first);
    if (FAILED(result)) {
      return fail_paint("waiting for guest output on the paint queue", result,
                        device->GetDeviceRemovedReason());
    }
  }
  paint_queue->ExecuteCommandLists(1, &execute_command_list);
  const bool ui_signaled = !execute_ui_drawers || ui_submission_tracker_.NextSubmission();
  const bool paint_signaled = paint_context_.paint_submission_tracker.NextSubmission();
  if (guest_output_consumer_lock.owns_lock()) {
    if (samples_guest_output) {
      guest_output_paint_submissions_[guest_output_mailbox_index].store(
          paint_signaled ? current_paint_submission : UINT64_MAX, std::memory_order_release);
    }
    // DXGI Present can block. Keep the mailbox available throughout that call.
    guest_output_consumer_lock.unlock();
  }
  if (!ui_signaled && check_paint_errors) {
    return fail_paint("signaling the UI submission fence", E_FAIL, device->GetDeviceRemovedReason());
  }
  if (!paint_signaled && check_paint_errors) {
    return fail_paint("signaling the paint fence", E_FAIL, device->GetDeviceRemovedReason());
  }
  const PresentSync present_sync =
      ChoosePresentSync(GetPaintConnectionVsync(), paint_context_.swap_chain_allows_tearing);
  UINT present_flags = 0;
#if !REX_PLATFORM_XBOX_UWP
  if (present_sync.sync_interval == 0) {
    present_flags =
        DXGI_PRESENT_RESTART | (present_sync.allow_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
  }
#endif
  HRESULT present_result;
  {
    rex::diagnostics::compile_trace::Scope trace_present(
        rex::diagnostics::compile_trace::Event::kPresent, "d3d12.dxgi_present", 0, 0);

    if (isolated_paint_queue_ && present_sync.sync_interval &&
        !paint_context_.swap_chain_blocking_present_only) {
      const DXGI_PRESENT_PARAMETERS no_dirty_rects{};
      const auto begin = std::chrono::steady_clock::now();
      const auto deadline = begin + std::chrono::milliseconds(110);
      unsigned retries = 0;
      do {
        present_result = paint_context_.swap_chain->Present1(
            present_sync.sync_interval, present_flags | DXGI_PRESENT_DO_NOT_WAIT, &no_dirty_rects);
        if (present_result != DXGI_ERROR_WAS_STILL_DRAWING) break;
        // Keep the current back buffer and sleep outside DXGI while it becomes available.
        if (std::chrono::steady_clock::now() >= deadline) break;
        ++retries;
        rex::platform::SleepFor(std::chrono::milliseconds(1));
      } while (true);
      if (present_result == DXGI_ERROR_INVALID_CALL) {
        paint_context_.swap_chain_blocking_present_only = true;
        REXUI_INFO("D3D12Presenter: DXGI nonblocking present unavailable for this swap chain");
      }
      const bool use_blocking_present = paint_context_.swap_chain_blocking_present_only ||
                                        present_result == DXGI_ERROR_WAS_STILL_DRAWING;
      if (retries && std::chrono::steady_clock::now() - begin >= std::chrono::milliseconds(16)) {
        REXUI_INFO("D3D12 busy present: retries={} blocking_fallback={}", retries,
                   use_blocking_present);
      }
      if (use_blocking_present) {
        present_result = paint_context_.swap_chain->Present(present_sync.sync_interval, present_flags);
      }
    } else {
      present_result = paint_context_.swap_chain->Present(present_sync.sync_interval, present_flags);
    }
    trace_present.Success(SUCCEEDED(present_result));
  }
  // Present may enqueue work internally even when it fails.
  const bool present_fence_signaled = paint_context_.present_submission_tracker.NextSubmission();
  if (check_paint_errors && (!present_fence_signaled || FAILED(present_result))) {
    const HRESULT removal_reason = device->GetDeviceRemovedReason();
    if (FAILED(present_result) &&
        (FAILED(removal_reason) || present_result == DXGI_ERROR_DEVICE_REMOVED ||
         present_result == DXGI_ERROR_DEVICE_RESET)) {
      return fail_paint("presenting the swap chain", present_result, removal_reason);
    }
    if (!present_fence_signaled) {
      return fail_paint("signaling the present fence", E_FAIL, removal_reason);
    }
  }
  provider_.DrainDiagnosticMessages();
  if (present_result == DXGI_STATUS_MODE_CHANGED)
    REXUI_INFO("D3D12Presenter: Display mode changed; refreshing swap chain");
  return detail::ClassifyPresentResult<PaintResult>(present_result);
}

bool D3D12Presenter::InitializePaintQueues() {
  ID3D12Device* device = provider_.GetDevice();
  const auto initialize_trackers = [&](ID3D12CommandQueue* queue) {
    return paint_context_.paint_submission_tracker.Initialize(device, queue) &&
           paint_context_.present_submission_tracker.Initialize(device, queue) &&
           ui_submission_tracker_.Initialize(device, queue);
  };
#if REX_PLATFORM_WIN32 && !REX_PLATFORM_XBOX_UWP && REX_ARCH_AMD64
  const bool isolation_requested = provider_.GetSettings().isolate_presentation_queue.Get();
  if (isolation_requested) {
    const auto desc = provider_.GetDirectQueue()->GetDesc();
    if (SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&isolated_paint_queue_))) &&
        initialize_trackers(isolated_paint_queue_.Get())) {
      if (provider_.GetSettings().device_lost_diagnostics.Get()) {
        isolated_paint_queue_->SetName(L"ReX paint and presentation queue");
      }
      REXUI_INFO("D3D12 presentation queue: requested=true isolated=true");
      return true;
    }
    isolated_paint_queue_.Reset();
    REXUI_WARN("D3D12Presenter: Failed to initialize an isolated paint queue, using the guest queue");
  }
  REXUI_INFO("D3D12 presentation queue: requested={} isolated=false", isolation_requested);
#endif
  return initialize_trackers(provider_.GetDirectQueue());
}

bool D3D12Presenter::InitializeSurfaceIndependent() {
#if !REX_PLATFORM_XBOX_UWP
  {
    Microsoft::WRL::ComPtr<IDXGIFactory5> dxgi_factory_5;
    if (SUCCEEDED(provider_.GetDXGIFactory()->QueryInterface(IID_PPV_ARGS(&dxgi_factory_5)))) {
      BOOL tearing_feature_data;
      dxgi_supports_tearing_ = SUCCEEDED(dxgi_factory_5->CheckFeatureSupport(
                                   DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing_feature_data,
                                   sizeof(tearing_feature_data))) &&
                               tearing_feature_data;
    }
  }
#endif

  ID3D12Device* device = provider_.GetDevice();

  D3D12_ROOT_PARAMETER
  guest_output_paint_root_parameters[static_cast<UINT>(GuestOutputPaintRootParameter::kCount)];
  D3D12_DESCRIPTOR_RANGE guest_output_paint_root_descriptor_range_source;
  guest_output_paint_root_descriptor_range_source.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  guest_output_paint_root_descriptor_range_source.NumDescriptors = 1;
  guest_output_paint_root_descriptor_range_source.BaseShaderRegister = 0;
  guest_output_paint_root_descriptor_range_source.RegisterSpace = 0;
  guest_output_paint_root_descriptor_range_source.OffsetInDescriptorsFromTableStart = 0;
  {
    D3D12_ROOT_PARAMETER& guest_output_paint_root_parameter_source =
        guest_output_paint_root_parameters[static_cast<UINT>(
            GuestOutputPaintRootParameter::kSource)];
    guest_output_paint_root_parameter_source.ParameterType =
        D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    guest_output_paint_root_parameter_source.DescriptorTable.NumDescriptorRanges = 1;
    guest_output_paint_root_parameter_source.DescriptorTable.pDescriptorRanges =
        &guest_output_paint_root_descriptor_range_source;
    guest_output_paint_root_parameter_source.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  }
  {
    D3D12_ROOT_PARAMETER& guest_output_paint_root_parameter_rect =
        guest_output_paint_root_parameters[static_cast<UINT>(
            GuestOutputPaintRootParameter::kRectangle)];
    guest_output_paint_root_parameter_rect.ParameterType =
        D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    guest_output_paint_root_parameter_rect.Constants.ShaderRegister = 0;
    guest_output_paint_root_parameter_rect.Constants.RegisterSpace = 0;
    guest_output_paint_root_parameter_rect.Constants.Num32BitValues =
        sizeof(GuestOutputPaintRectangleConstants) / sizeof(u32);
    guest_output_paint_root_parameter_rect.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
  }
  D3D12_ROOT_PARAMETER& guest_output_paint_root_parameter_effect_constants =
      guest_output_paint_root_parameters[static_cast<UINT>(
          GuestOutputPaintRootParameter::kEffectConstants)];
  guest_output_paint_root_parameter_effect_constants.ParameterType =
      D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  guest_output_paint_root_parameter_effect_constants.Constants.ShaderRegister = 0;
  guest_output_paint_root_parameter_effect_constants.Constants.RegisterSpace = 0;
  guest_output_paint_root_parameter_effect_constants.ShaderVisibility =
      D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_STATIC_SAMPLER_DESC guest_output_paint_root_sampler;
  guest_output_paint_root_sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  guest_output_paint_root_sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  guest_output_paint_root_sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  guest_output_paint_root_sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  guest_output_paint_root_sampler.MipLODBias = 0.0f;
  guest_output_paint_root_sampler.MaxAnisotropy = 1;
  guest_output_paint_root_sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
  guest_output_paint_root_sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
  guest_output_paint_root_sampler.MinLOD = 0.0f;
  guest_output_paint_root_sampler.MaxLOD = 0.0f;
  guest_output_paint_root_sampler.ShaderRegister = 0;
  guest_output_paint_root_sampler.RegisterSpace = 0;
  guest_output_paint_root_sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC guest_output_paint_root_signature_desc;
  guest_output_paint_root_signature_desc.NumParameters =
      static_cast<UINT>(GuestOutputPaintRootParameter::kCount);
  guest_output_paint_root_signature_desc.pParameters = guest_output_paint_root_parameters;
  guest_output_paint_root_signature_desc.NumStaticSamplers = 1;
  guest_output_paint_root_signature_desc.pStaticSamplers = &guest_output_paint_root_sampler;
  guest_output_paint_root_signature_desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
  guest_output_paint_root_parameter_effect_constants.Constants.Num32BitValues =
      sizeof(BilinearConstants) / sizeof(u32);
  {
    ID3D12RootSignature* guest_output_paint_root_signature =
        objects::CreateRootSignature(provider_, guest_output_paint_root_signature_desc);
    if (!guest_output_paint_root_signature) {
      REXUI_FAIL(false,
                 "D3D12Presenter: Failed to create the guest output bilinear "
                 "filtering presentation root signature");
    }
    *(guest_output_paint_root_signatures_[kGuestOutputPaintRootSignatureIndexBilinear]
          .ReleaseAndGetAddressOf()) = guest_output_paint_root_signature;
  }

  auto guest_output_paint_pipeline_desc = objects::BuildGraphicsPipelineStateDesc();
  guest_output_paint_pipeline_desc.VS.pShaderBytecode = shaders::kGuestOutputTriangleStripRectVS;
  guest_output_paint_pipeline_desc.VS.BytecodeLength =
      sizeof(shaders::kGuestOutputTriangleStripRectVS);
  guest_output_paint_pipeline_desc.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  guest_output_paint_pipeline_desc.SampleMask = UINT_MAX;
  guest_output_paint_pipeline_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  guest_output_paint_pipeline_desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  guest_output_paint_pipeline_desc.RasterizerState.DepthClipEnable = TRUE;
  guest_output_paint_pipeline_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  guest_output_paint_pipeline_desc.NumRenderTargets = 1;
  guest_output_paint_pipeline_desc.SampleDesc.Count = 1;
  for (size_t i = 0; i < static_cast<size_t>(GuestOutputPaintEffect::kCount); ++i) {
    GuestOutputPaintEffect guest_output_paint_effect = static_cast<GuestOutputPaintEffect>(i);
    switch (guest_output_paint_effect) {
      case GuestOutputPaintEffect::kBilinear:
        guest_output_paint_pipeline_desc.PS.pShaderBytecode = shaders::kGuestOutputBilinearPS;
        guest_output_paint_pipeline_desc.PS.BytecodeLength =
            sizeof(shaders::kGuestOutputBilinearPS);
        break;
      case GuestOutputPaintEffect::kBilinearDither:
        guest_output_paint_pipeline_desc.PS.pShaderBytecode = shaders::kGuestOutputBilinearDitherPS;
        guest_output_paint_pipeline_desc.PS.BytecodeLength =
            sizeof(shaders::kGuestOutputBilinearDitherPS);
        break;
      default:
        continue;
    }
    guest_output_paint_pipeline_desc.pRootSignature =
        guest_output_paint_root_signatures_[GetGuestOutputPaintRootSignatureIndex(
                                                guest_output_paint_effect)]
            .Get();
    guest_output_paint_pipeline_desc.RTVFormats[0] = kSwapChainFormat;
    if (FAILED(rex::diagnostics::compile_trace::Call(rex::diagnostics::compile_trace::Event::kHelperGraphics,
        "src/gpu/xenos/host/d3d12/d3d12_presenter.cpp:675",
        rex::diagnostics::compile_trace::HelperKey(rex::diagnostics::compile_trace::HelperKind::kPresenter, u64(i)),
        [&] {
          return device->CreateGraphicsPipelineState(
            &guest_output_paint_pipeline_desc, IID_PPV_ARGS(&guest_output_paint_pipelines_[i]));
        }))) {
      REXUI_FAIL(false,
                 "D3D12Presenter: Failed to create the guest output painting "
                 "pipeline for effect {} writing to a swap chain buffer",
                 i);
    }
  }

  if (!InitializePaintQueues()) {
    return false;
  }

  for (Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& paint_command_allocator_ref :
       paint_context_.command_allocators) {
    if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              IID_PPV_ARGS(&paint_command_allocator_ref)))) {
      REXUI_FAIL(false,
                 "D3D12Presenter: Failed to create a command allocator for drawing to "
                 "a swap chain");
    }
  }
  if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                       paint_context_.command_allocators[0].Get(), nullptr,
                                       IID_PPV_ARGS(&paint_context_.command_list)))) {
    REXUI_FAIL(false,
               "D3D12Presenter: Failed to create the command list for drawing to a "
               "swap chain");
  }
  if (provider_.GetSettings().device_lost_diagnostics.Get()) {
    paint_context_.command_list->SetName(L"ReX UI paint (loading screen and guest output)");
    for (auto& allocator : paint_context_.command_allocators) {
      allocator->SetName(L"ReX UI paint allocator");
    }
  }
  // Command lists are created open, so close it before the first Reset.
  paint_context_.command_list->Close();

  D3D12_DESCRIPTOR_HEAP_DESC rtv_heap_desc;
  rtv_heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  rtv_heap_desc.NumDescriptors = PaintContext::kRTVCount;
  rtv_heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  rtv_heap_desc.NodeMask = 0;
  if (FAILED(
          device->CreateDescriptorHeap(&rtv_heap_desc, IID_PPV_ARGS(&paint_context_.rtv_heap)))) {
    REXUI_FAIL(false,
               "D3D12Presenter: Failed to create an RTV descriptor heap with {} "
               "descriptors",
               rtv_heap_desc.NumDescriptors);
  }

  D3D12_DESCRIPTOR_HEAP_DESC view_heap_desc;
  view_heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  view_heap_desc.NumDescriptors = PaintContext::kViewCount;
  view_heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  view_heap_desc.NodeMask = 0;
  if (FAILED(
          device->CreateDescriptorHeap(&view_heap_desc, IID_PPV_ARGS(&paint_context_.view_heap)))) {
    REXUI_FAIL(false,
               "D3D12Presenter: Failed to create a shader visible CBV/SRV/UAV "
               "descriptor heap with {} descriptors",
               view_heap_desc.NumDescriptors);
  }

  if (!guest_output_resource_refresher_submission_tracker_.Initialize(device, provider_.GetDirectQueue())) {
    return false;
  }

#if REX_PLATFORM_XBOX_UWP
  try {
    guest_output_preparation_worker_ =
        std::jthread([this](std::stop_token stop) { PrepareGuestOutput(stop); });
  } catch (const std::system_error& error) {
    REXUI_WARN("Xbox D3D12 guest output preparation worker failed to start: {}", error.what());
  }
#endif
  return InitializeCommonSurfaceIndependent();
}

}  // namespace rex::gpu::d3d12
