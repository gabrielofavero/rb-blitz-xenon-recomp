/**
 * @file        gpu/xenos_graphics_driver.h
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#include <rex/gpu/graphics_driver.h>
#include <rex/gpu/graphics_anti_aliasing.h>
#include <rex/gpu/graphics_preparation_service.h>
#include <rex/gpu/texture_override.h>
#include <rex/types.h>

namespace rex::gpu {

/**
 * A Xenos GPU. It adds what the guest kernel needs beyond presenting. GraphicsSystem routes the
 * kernel's calls here only when the title requires the Xenos family.
 */
class IXenosGraphicsDriver : public IGraphicsDriver {
 public:
  IXenosGraphicsDriver* AsXenos() final { return this; }

  /**
   * Starts reading commands from the guest ring buffer. Guest thread.
   *
   * @param size_log2 Log2 of its size in quadwords.
   */
  virtual void InitializeRingBuffer(u32 address, u32 size_log2) = 0;

  /**
   * Writes the ring's read pointer to guest memory as commands complete. Guest thread.
   *
   * @param address Guest physical address to write it to.
   * @param block_size_log2 Log2 of the quadwords between writes.
   */
  virtual void EnableReadPointerWriteBack(u32 address, u32 block_size_log2) = 0;

  /** Optional source, installed before the command processor starts. */
  virtual bool SetTextureOverrideSource(std::shared_ptr<ITextureOverrideSource>) { return false; }

  /** Preparation is optional for a driver without persistent pipeline storage. */
  virtual bool SetShaderStorageDeferred(bool) { return false; }
  virtual bool BeginShaderStoragePreparation(const std::filesystem::path&, u32, u64) {
    return false;
  }
  virtual void RequestCancelShaderStoragePreparation() {}
  virtual GraphicsPreparationProgress QueryShaderStoragePreparation() const { return {}; }

  /** Reads a GPU register for the guest. Any guest thread. */
  virtual u32 ReadRegister(u32 index) = 0;

  /** Writes a GPU register for the guest. Any guest thread. */
  virtual void WriteRegister(u32 index, u32 value) = 0;

  virtual AntiAliasingQueueResult QueueAntiAliasing(AntiAliasingMode, u64) {
    return AntiAliasingQueueResult::kUnavailable;
  }
  virtual AntiAliasingReceipt GetAntiAliasingReceipt() const { return {}; }
};

}  // namespace rex::gpu
