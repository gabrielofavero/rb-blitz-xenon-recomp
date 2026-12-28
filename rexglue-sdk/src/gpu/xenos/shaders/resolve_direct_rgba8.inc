// Tiled addressing and byte order follow the Xenia resolve shaders.
// Copyright 2022 Ben Vanik. All rights reserved.
// Released under the BSD license. See LICENSE in the project root.

// Groups of four RGBA8 pixels are consecutive in guest memory, and scaled
// subunits within each group are stored in column-major order.
uint TiledFourPixelOffset(uint2 host_pixel) {
  uint2 host_unit = uint2(host_pixel.x >> 2u, host_pixel.y);
  uint2 guest_unit = host_unit / constants.scale;
  uint2 guest_pixel = uint2(guest_unit.x << 2u, guest_unit.y);
  uint x = guest_pixel.x;
  uint y = guest_pixel.y;
  uint macro_offset = ((x >> 5u) + (y >> 5u) * constants.dest_pitch_tiles) << 9u;
  uint micro_offset = ((x & 7u) + ((y & 14u) << 2u)) << 2u;
  uint offset = macro_offset + ((micro_offset & ~15u) << 1u) +
                (micro_offset & 15u) + ((y & 1u) << 4u);
  uint guest_offset = ((offset & ~511u) << 3u) + ((y & 16u) << 7u) +
                      ((offset & 448u) << 2u) +
                      (((((y & 8u) >> 2u) + (x >> 3u)) & 3u) << 6u) +
                      (offset & 63u);
  uint2 subunit = host_unit - guest_unit * constants.scale;
  return ((constants.dest_base_bytes + guest_offset * constants.scale.x * constants.scale.y) >>
          4u) + subunit.x * constants.scale.y + subunit.y;
}

uint LoadPixel(uint2 region_pixel) {
  uint2 pixel = constants.source_origin + max(region_pixel, constants.fill);
  float4 color = FETCH_COLOR(pixel, constants.flags & 3u);
  // Match the host render-target dump's UNORM8 conversion.
  uint4 rgba = uint4(color * 255.0f + 0.5f);
  if ((constants.flags & 32u) != 0u) {
    rgba = rgba.bgra;
  }
  return rgba.x | (rgba.y << 8u) | (rgba.z << 16u) | (rgba.w << 24u);
}

void ResolvePixelGroup(uint2 thread_id) {
  uint2 pixel = uint2(thread_id.x << 2u, thread_id.y);
  if (pixel.x >= constants.extent.x || pixel.y >= constants.extent.y) {
    return;
  }
  uint4 rgba = uint4(LoadPixel(pixel), LoadPixel(pixel + uint2(1u, 0u)),
                     LoadPixel(pixel + uint2(2u, 0u)), LoadPixel(pixel + uint2(3u, 0u)));
#ifdef REX_DIRECT_WRITE_THROUGH
  WRITE_THROUGH_RGBA8(pixel + constants.dest_origin, rgba);
#endif
#ifdef REX_DEFER_CANONICAL_RESOLVE
  // Each complete logical group can be reconstructed from the native image. Preserve padded
  // rows and any edge group that extends past the logical texture in the canonical backing.
  if ((constants.flags & 64u) != 0u &&
      pixel.x + 4u <= constants.texture_width && pixel.y < constants.texture_height) {
    return;
  }
#endif
  uint endian = (constants.flags >> 2u) & 7u;
  if (endian == 1u || endian == 2u) {
    rgba = ((rgba & 0x00FF00FFu) << 8u) | ((rgba & 0xFF00FF00u) >> 8u);
  }
  if (endian == 2u || endian == 3u) {
    rgba = (rgba << 16u) | (rgba >> 16u);
  }
  dest[TiledFourPixelOffset(pixel + constants.dest_origin)] = rgba;
}
