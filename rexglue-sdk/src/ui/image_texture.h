// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once
#include <rex/platform.h>
namespace rex::ui::detail {
// Current context only. The ImGui host calls these before each frame and shutdown.
REX_API void CollectImageTextures();
REX_API void ReleaseImageTextures();
}  // namespace rex::ui::detail
