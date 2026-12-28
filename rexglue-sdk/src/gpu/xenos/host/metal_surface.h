// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once
#include <rex/types.h>
namespace rex::gpu {
/** Restore the committed extent after replacement swapchain retirement. Apple only. */
bool RestoreMetalDrawableSize(void* layer, u32 width, u32 height);
}
