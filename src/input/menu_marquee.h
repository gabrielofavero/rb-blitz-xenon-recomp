// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace rb_blitz::input {

struct GlyphEdgeVertex {
  float position, texture;
};

enum class GlyphScrollAxis { kHorizontal, kVertical };

// RndText emits each quad in top-left, bottom-left, bottom-right, top-right
// order. Interpolate the atlas coordinate along each clipped edge.
inline std::array<GlyphEdgeVertex, 4> ClipMenuGlyph(
    const std::array<GlyphEdgeVertex, 4>& glyph, float shift, float low, float high,
    GlyphScrollAxis axis = GlyphScrollAxis::kHorizontal) {
  auto clipped = glyph;
  const std::size_t opposite = axis == GlyphScrollAxis::kVertical ? 1 : 3;
  for (std::size_t corner = 0; corner < glyph.size(); ++corner) {
    const auto& from = glyph[corner];
    const auto& to = glyph[corner ^ opposite];
    const float position = from.position + shift;
    clipped[corner].position = std::clamp(position, low, high);
    if (position != clipped[corner].position && from.position != to.position) {
      const float t = std::clamp((clipped[corner].position - position) /
                                 (to.position - from.position), 0.f, 1.f);
      clipped[corner].texture = std::lerp(from.texture, to.texture, t);
    }
  }
  return clipped;
}

}  // namespace rb_blitz::input
