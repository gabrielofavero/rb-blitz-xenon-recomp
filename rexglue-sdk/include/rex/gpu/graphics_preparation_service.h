// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <filesystem>
#include <rex/gpu/graphics_preparation.h>
#include <rex/module.h>
#include <rex/types.h>

namespace rex::gpu {

/** Optional graphics-module service. Calls are serialized with title attach/detach.
 * Begin queues work without waiting for translations or native pipeline creation.
 * Query returns a snapshot; an empty cache never establishes coverage.
 */
REX_DECLARE_INTERFACE(IGraphicsPreparation, 1)
  /** Set before title attachment. Defers automatic import to an explicit Begin call.
   * Returns false if the driver cannot change policy or a title is attached.
   */
  virtual bool SetShaderStorageDeferred(bool deferred) = 0;
  virtual bool BeginShaderStoragePreparation(const std::filesystem::path& root,
                                             u32 title_id, u64 configuration = 0) = 0;
  virtual void RequestCancelShaderStoragePreparation() = 0;
  virtual GraphicsPreparationProgress QueryShaderStoragePreparation() const = 0;
};

}  // namespace rex::gpu
