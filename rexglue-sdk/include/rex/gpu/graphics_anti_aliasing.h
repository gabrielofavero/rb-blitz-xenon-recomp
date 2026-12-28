// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <rex/module.h>
#include <rex/types.h>

namespace rex::gpu {

enum class AntiAliasingMode : u8 { kNone, kNative2x, kFxaa, kFxaaExtreme };
enum class AntiAliasingQueueResult : u8 { kUnavailable, kNeedsRestart, kQueued };

struct AntiAliasingReceipt {
  u64 ticket = 0;
  bool applied = false;
};

/** Optional swap post effect control. Calls are serialized with title attach and detach.
 * Queue requests use nonzero tickets. A receipt identifies the first submitted output that
 * consumed or declined the request. Native sample layout is fixed for the attached title.
 */
REX_DECLARE_INTERFACE(IGraphicsAntiAliasing, 1)
  virtual AntiAliasingQueueResult QueueAntiAliasing(AntiAliasingMode mode, u64 ticket) = 0;
  virtual AntiAliasingReceipt GetAntiAliasingReceipt() const = 0;
};

}  // namespace rex::gpu
