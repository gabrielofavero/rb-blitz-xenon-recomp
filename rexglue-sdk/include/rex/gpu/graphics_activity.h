// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once
#include <rex/module.h>
#include <rex/result.h>

namespace rex::gpu {
REX_DECLARE_INTERFACE(IGraphicsActivity, 1)
  /** UI thread. Suspend stops new queue calls and waits for GPU completion.
   * Failed drain or resume returns an error and keeps new submissions blocked.
   */
  [[nodiscard]] virtual Result<void> SetActive(bool active) = 0;
  /** Release blocked host queue callers before shutdown joins. */
  virtual void ResumeForShutdown() = 0;
  /** UI thread: drawable visibility. The present thread skips unavailable surfaces. */
  virtual void SetSurfaceVisible(bool visible) = 0;
};
}  // namespace rex::gpu
