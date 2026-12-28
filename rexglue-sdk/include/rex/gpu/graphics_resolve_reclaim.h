#pragma once

#include <rex/module.h>

namespace rex::gpu {

/** Optional Xbox D3D12 reclamation of completed, invalidated scaled resolve buffers. */
REX_DECLARE_INTERFACE(IGraphicsResolveReclaim, 1)
  /** Requests reclamation at the next GPU frame boundary without waiting on the caller. */
  virtual void RequestUnusedResolveReclaim() = 0;
};

}  // namespace rex::gpu
