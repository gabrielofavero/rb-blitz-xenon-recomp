/**
 * @file        gpu/graphics_system.h
 * @brief       The graphics system the app owns
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <chrono>
#include <memory>

#include <rex/overlay_renderer.h>
#include <rex/gpu/graphics_driver.h>
#include <rex/gpu/graphics_system.h>
#include <rex/gpu/graphics_activity.h>
#include <rex/gpu/graphics_anti_aliasing.h>
#include <rex/gpu/graphics_preparation_service.h>
#include <rex/gpu/texture_override.h>
#include <rex/utility.h>

#include <rex/logging/log_category.h>

#include "gpu/graphics_control.h"

REXLOG_TABLE(kGraphicsLog, gpu)

namespace rex::gpu {
class TextureOverrideRegistry;

/** Runs the graphics driver and routes the Vd calls. The app starts and stops it. */
class GraphicsSystem final : public rex::gpu::IGraphicsSystem, public IGraphicsControl,
                             public IGraphicsPreparation, public IGraphicsPresentation,
                             public ITextureOverrides, public IGraphicsActivity,
                             public IGraphicsAntiAliasing, public IGraphicsOutputPreparation {
 public:
  GraphicsSystem();
  ~GraphicsSystem() override;

  rex::gpu::GraphicsSettings& GetSettings() override { return settings_; }
  bool HasDriver() const override;
  std::string GetDriverName() const override;
  Result<ScopeGuard> RegisterProvider(std::shared_ptr<ITextureOverrideProvider> provider) override;
  void Invalidate() override;
  Result<void> SetActive(bool active) override;
  void ResumeForShutdown() override;
  void SetSurfaceVisible(bool visible) override;
  bool SetShaderStorageDeferred(bool deferred) override;
  bool BeginShaderStoragePreparation(const std::filesystem::path& root, u32 title_id,
                                     u64 configuration = 0) override;
  void RequestCancelShaderStoragePreparation() override;
  GraphicsPreparationProgress QueryShaderStoragePreparation() const override;
  AntiAliasingQueueResult QueueAntiAliasing(AntiAliasingMode mode, u64 ticket) override;
  AntiAliasingReceipt GetAntiAliasingReceipt() const override;
  PresentationState GetPresentationState() const override;
  bool CaptureGuestOutput(CaptureImage& image) override;
  void RequestGuestOutputPreparation(const GuestOutputPreparation& request) override;
  GuestOutputPreparationState ClaimGuestOutputPreparation(bool claim) override;
  void ReportFrame() override;
  rex::gpu::FrameStats GetFrameStats() const override;

  [[nodiscard]] Result<void> AttachTitle(const TitleInfo& info, IPhysicalMemory& memory,
                                         IPhysicalWriteWatch& watch,
                                         IGuestInterrupts& interrupts) override;
  void DetachTitle() override;
  void InitializeRingBuffer(u32 address, u32 size_log2) override;
  void EnableReadPointerWriteBack(u32 address, u32 block_size_log2) override;
  u32 ReadRegister(u32 index) override;
  void WriteRegister(u32 index, u32 value) override;
  void OnSurfaceResized(u32 width, u32 height) override;
  void SetUIPump(MoveOnlyFunction<bool(std::chrono::milliseconds)> serve) override;

  /**
   * Starts the present thread.
   *
   * @param graphics_driver The driver, or null to run without one.
   * @return Success, or the reason the system cannot start.
   */
  [[nodiscard]] Result<void> Start(rex::gpu::IGraphicsDriver* graphics_driver);

  void Stop();

  /**
   * Sets what draws the overlays in each present.
   *
   * @param hook Called on the present thread between BeginPresent and EndPresent.
   */
  void SetOverlayHook(MoveOnlyFunction<void(IOverlayRenderer&)> hook);

  /** Reports whether the driver is a Xenos driver that receives the Vd calls. */
  bool HasXenos() const;

 private:
  rex::gpu::GraphicsSettings settings_;
  bool shader_storage_deferred_ = false;
  bool texture_overrides_supported_ = false;
  std::shared_ptr<TextureOverrideRegistry> texture_overrides_;
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace rex::gpu
