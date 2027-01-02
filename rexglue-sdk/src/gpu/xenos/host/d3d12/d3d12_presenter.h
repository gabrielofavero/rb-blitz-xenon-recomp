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

#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <utility>

#include <rex/math.h>
#include <rex/platform.h>
#if REX_PLATFORM_XBOX_UWP
#include <condition_variable>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#endif
#include "gpu/xenos/host/d3d12/d3d12_provider.h"
#include "gpu/xenos/host/d3d12/d3d12_submission_tracker.h"
#include "gpu/xenos/host/presenter.h"
#include "gpu/xenos/host/surface.h"
#include <rex/types.h>
#include <rex/utility.h>

namespace rex::gpu::d3d12 {

class D3D12OverlayDrawContext final : public gpu::OverlayDrawContext {
 public:
  D3D12OverlayDrawContext(Presenter& presenter, u32 render_target_width, u32 render_target_height,
                          ID3D12GraphicsCommandList* command_list, UINT64 submission_index_current,
                          UINT64 submission_index_completed)
      : gpu::OverlayDrawContext(&presenter, render_target_width, render_target_height),
        command_list_(command_list),
        submission_index_current_(submission_index_current),
        submission_index_completed_(submission_index_completed) {}

  ID3D12GraphicsCommandList* GetCommandList() const { return command_list_.Get(); }
  UINT64 GetSubmissionIndexCurrent() const { return submission_index_current_; }
  UINT64 GetSubmissionIndexCompleted() const { return submission_index_completed_; }

 private:
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> command_list_;
  UINT64 submission_index_current_;
  UINT64 submission_index_completed_;
};

class D3D12Presenter final : public Presenter {
  struct Key {};

 public:
  explicit D3D12Presenter(Key, HostGPULossCallback host_gpu_loss_callback,
                          const XenosGraphicsDriverBase& driver, const D3D12Provider& provider)
      : Presenter(std::move(host_gpu_loss_callback), driver), provider_(provider) {}

  bool CaptureGuestOutput(CaptureImage& image) override;
#if REX_PLATFORM_XBOX_UWP
  struct ResizeAttachment {
    D3D12_RESOURCE_DESC desc;
    D3D12_CLEAR_VALUE clear;
    D3D12_RESOURCE_STATES initial_state;
  };
  static constexpr size_t kResizeAttachmentCount = 24;
  void RequestGuestOutputPreparation(const GuestOutputPreparation& request);
  GuestOutputPreparationState ClaimGuestOutputPreparation(bool claim);
  std::optional<std::pair<u64, GuestOutputPreparation>> ReadPendingAttachmentPreparation();
  void SubmitAttachmentPreparation(u64 revision, std::span<const ResizeAttachment> specs);
  Microsoft::WRL::ComPtr<ID3D12Resource> TakePreparedResizeAttachment(
      const D3D12_RESOURCE_DESC& desc, const D3D12_CLEAR_VALUE& clear);
#endif

  static constexpr DXGI_FORMAT kGuestOutputFormat = DXGI_FORMAT_R10G10B10A2_UNORM;
  static constexpr D3D12_RESOURCE_STATES kGuestOutputInternalState =
      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

  /** Format used internally by Windows composition. */
  static constexpr DXGI_FORMAT kSwapChainFormat = DXGI_FORMAT_B8G8R8A8_UNORM;

  /** Refresh context whose callback must use the main direct queue of the provider. */
  class D3D12GuestOutputRefreshContext final : public GuestOutputRefreshContext {
   public:
    D3D12GuestOutputRefreshContext(bool& is_8bpc_out_ref, ID3D12Resource* resource)
        : GuestOutputRefreshContext(is_8bpc_out_ref), resource_(resource) {}

    /**
     * Returns the UAV capable output resource in kGuestOutputFormat.
     *
     * The callback starts in kGuestOutputInternalState and must transition back to it before
     * finishing.
     */
    ID3D12Resource* GetResourceUAVCapable() const { return resource_.Get(); }

   private:
    Microsoft::WRL::ComPtr<ID3D12Resource> resource_;
  };

  static std::unique_ptr<D3D12Presenter> Create(HostGPULossCallback host_gpu_loss_callback,
                                                const XenosGraphicsDriverBase& driver,
                                                const D3D12Provider& provider) {
    auto presenter = std::make_unique<D3D12Presenter>(Key{}, std::move(host_gpu_loss_callback),
                                                      driver, provider);
    if (!presenter->InitializeSurfaceIndependent()) {
      return nullptr;
    }
    return presenter;
  }

  ~D3D12Presenter();

  const D3D12Provider& GetProvider() const { return provider_; }

  gpu::Surface::TypeFlags GetSupportedSurfaceTypes() const override;

  void AwaitUISubmissionCompletionFromUIThread(UINT64 submission_index) {
    ui_submission_tracker_.AwaitSubmissionCompletion(submission_index);
  }

 protected:
  SurfacePaintConnectResult ConnectOrReconnectPaintingToSurfaceFromUIThread(
      gpu::Surface& new_surface, u32 new_surface_width, u32 new_surface_height, bool was_paintable,
      bool& is_vsync_implicit_out) override;
  void DriverDisconnectPaintingFromSurface() override;

  bool DriverRefreshGuestOutput(
      u32 mailbox_index, u32 frontbuffer_width, u32 frontbuffer_height,
      rex::MoveOnlyFunction<bool(GuestOutputRefreshContext& context)> refresher,
      bool& is_8bpc_out) override;

  PaintResult DriverPaintAndPresent(bool execute_ui_drawers) override;

 private:
  Microsoft::WRL::ComPtr<ID3D12Resource> CreateGuestOutputTexture(u32 width, u32 height) const;
#if REX_PLATFORM_XBOX_UWP
  void PrepareGuestOutput(std::stop_token stop);
  Microsoft::WRL::ComPtr<ID3D12Resource> TakePreparedGuestOutput(u32 width, u32 height);
#endif

  struct GuestOutputPaintRectangleConstants {
    union {
      struct {
        f32 x;
        f32 y;
      };
      f32 offset[2];
    };
    union {
      struct {
        f32 width;
        f32 height;
      };
      f32 size[2];
    };
  };

  enum class GuestOutputPaintRootParameter : u8 {
    kSource,
    kRectangle,
    kEffectConstants,

    kCount,
  };

  enum GuestOutputPaintRootSignatureIndex : u8 {
    kGuestOutputPaintRootSignatureIndexBilinear,

    kGuestOutputPaintRootSignatureCount,
  };

  static constexpr GuestOutputPaintRootSignatureIndex GetGuestOutputPaintRootSignatureIndex(
      GuestOutputPaintEffect effect) {
    switch (effect) {
      case GuestOutputPaintEffect::kBilinear:
      case GuestOutputPaintEffect::kBilinearDither:
        return kGuestOutputPaintRootSignatureIndexBilinear;
      default:
        REX_UNHANDLED_CASE(effect);
        return kGuestOutputPaintRootSignatureCount;
    }
  }

  struct PaintContext : public rex::NonCopyable {
    explicit PaintContext() = default;

    static constexpr u32 kMaxSwapChainBufferCount = 3;

    enum RTVIndex : u8 {
      kRTVIndexSwapChainBuffer0,

      kRTVCount = kRTVIndexSwapChainBuffer0 + kMaxSwapChainBufferCount,
    };

    enum ViewIndex : u8 {
      kViewIndexGuestOutput0SRV,

      kViewCount = kViewIndexGuestOutput0SRV + kGuestOutputMailboxSize,
    };

    void AwaitSwapChainUsageCompletion() {
      present_submission_tracker.AwaitAllSubmissionsCompletion();
      paint_submission_tracker.AwaitAllSubmissionsCompletion();
    }

    void DestroySwapChain();

    /** Signaled before presenting. */
    D3D12SubmissionTracker paint_submission_tracker;
    /** Signaled after presenting. */
    D3D12SubmissionTracker present_submission_tracker;

    std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, kMaxSwapChainBufferCount>
        command_allocators;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> command_list;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtv_heap;
    /** Shader visible CBV/SRV/UAV heap. */
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> view_heap;

    /**
     * Pairs of the paint submission index of last use and the nullable guest output texture.
     *
     * Indices are not mailbox indices. A reference missing from the array replaces the most
     * outdated one after awaiting its last paint usage.
     */
    std::array<std::pair<UINT64, Microsoft::WRL::ComPtr<ID3D12Resource>>, kGuestOutputMailboxSize>
        guest_output_resource_paint_refs;

    u32 swap_chain_width = 0;
    u32 swap_chain_height = 0;
    bool swap_chain_allows_tearing = false;
    bool swap_chain_blocking_present_only = false;
    Microsoft::WRL::ComPtr<IDXGISwapChain3> swap_chain;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, kMaxSwapChainBufferCount> swap_chain_buffers;
  };

  bool InitializeSurfaceIndependent();
  bool InitializePaintQueues();

  ID3D12CommandQueue* GetPaintQueue() const {
    return isolated_paint_queue_ ? isolated_paint_queue_.Get() : provider_.GetDirectQueue();
  }

  const D3D12Provider& provider_;
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> isolated_paint_queue_;

  /** True when DXGI supports DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING, used for variable refresh rate. */
  bool dxgi_supports_tearing_ = false;

  /** Destroyed only after awaiting main target usage completion. */
  std::array<Microsoft::WRL::ComPtr<ID3D12RootSignature>, kGuestOutputPaintRootSignatureCount>
      guest_output_paint_root_signatures_;
  std::array<Microsoft::WRL::ComPtr<ID3D12PipelineState>,
             static_cast<size_t>(GuestOutputPaintEffect::kCount)>
      guest_output_paint_pipelines_;

  /**
   * Pairs of the refresher fence value of the last refresh and the nullable guest output texture.
   *
   * Indexed by mailbox index.
   */
  using GuestOutputResource = std::pair<UINT64, Microsoft::WRL::ComPtr<ID3D12Resource>>;
  std::array<GuestOutputResource, kGuestOutputMailboxSize> guest_output_resources_{};
  // Published before allowing another consumer to release the acquired mailbox slot.
  // UINT64_MAX marks paint work for which a fence signal could not be queued.
  std::array<std::atomic<UINT64>, kGuestOutputMailboxSize> guest_output_paint_submissions_{};
  // Only the refresh thread mutates these references. Paint and capture hold
  // separate references until their own submissions stop using the image.
  std::array<GuestOutputResource, kGuestOutputMailboxSize> retired_guest_output_resources_{};
  D3D12SubmissionTracker guest_output_resource_refresher_submission_tracker_;
#if REX_PLATFORM_XBOX_UWP
  std::mutex guest_output_preparation_mutex_;
  std::condition_variable_any guest_output_preparation_changed_;
  std::pair<u32, u32> requested_guest_output_extent_{};
  std::pair<u32, u32> prepared_guest_output_extent_{};
  u64 guest_output_preparation_revision_ = 0;
  GuestOutputPreparation output_preparation_request_;
  GuestOutputPreparationState output_preparation_state_ = GuestOutputPreparationState::kUnavailable;
  bool output_preparation_claimed_ = false;
  bool attachment_plan_ready_ = false;
  std::atomic<bool> attachment_plan_pending_{false};
  size_t attachment_plan_count_ = 0;
  std::array<ResizeAttachment, kResizeAttachmentCount> attachment_plan_{};
  struct PreparedAttachment {
    ResizeAttachment spec;
    Microsoft::WRL::ComPtr<ID3D12Resource> texture;
  };
  std::array<PreparedAttachment, kResizeAttachmentCount> prepared_attachments_{};
  u64 prepared_attachment_revision_ = 0;
  std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, kGuestOutputMailboxSize> prepared_guest_output_{};
  std::jthread guest_output_preparation_worker_;
#endif

  /** Submission tracker whose indices go to UI drawers, accessed from the UI thread only. */
  D3D12SubmissionTracker ui_submission_tracker_;

  /**
   * Accessed only by the thread that paints, manages the surface connection, or initializes and
   * shuts down the presenter.
   */
  PaintContext paint_context_;
};

}  // namespace rex::gpu::d3d12
