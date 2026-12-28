// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once
#include <rex/module.h>
#include <rex/result.h>

namespace rex::apu {
REX_DECLARE_INTERFACE(IAudioActivity, 1)
  /** Any thread. Inactive returns after in-flight guest mix callbacks finish;
   * later device callbacks produce silence without consuming guest frames.
   */
  virtual void SetActive(bool active) = 0;
};
}  // namespace rex::apu
