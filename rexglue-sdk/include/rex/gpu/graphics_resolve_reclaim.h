#pragma once

#include <rex/module.h>

namespace rex::gpu {

/** Optional Xbox D3D12 reclamation of completed graphics backing. */
REX_DECLARE_INTERFACE(IGraphicsResolveReclaim, 2)
  /** Requests reclamation at the next GPU frame boundary without waiting on the caller. */
  virtual void RequestUnusedResolveReclaim() = 0;
  /** Reclaims idle backing during song loading, plus cold textures up to the headroom deficit. */
  virtual void RequestSongEntryReclaim(u64 texture_bytes) = 0;
};

}  // namespace rex::gpu
