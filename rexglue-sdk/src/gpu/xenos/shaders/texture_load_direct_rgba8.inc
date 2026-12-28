// Guest addressing and byte conversion for the 2D RGBA8 texture-cache load.
uint TiledRGBA8ByteOffset(uint x, uint y, uint pitch) {
  uint macro = ((x >> 5u) + (y >> 5u) * (pitch >> 5u)) << 9u;
  uint micro = ((x & 7u) + ((y & 14u) << 2u)) << 2u;
  uint offset = macro + ((micro & ~15u) << 1u) + (micro & 15u) + ((y & 1u) << 4u);
  return ((offset & ~511u) << 3u) + ((y & 16u) << 7u) + ((offset & 448u) << 2u) +
         (((((y & 8u) >> 2u) + (x >> 3u)) & 3u) << 6u) + (offset & 63u);
}

UVec4 LoadRGBA8Subunit(uint x, uint y) {
#ifdef SCALED_LOAD
  // Four guest RGBA8 pixels form each scaled unit. Host subunits are column-major.
  uint sx = (FLAGS >> 4u) & 7u;
  uint sy = (FLAGS >> 7u) & 7u;
  uint x_subunit = x >> 2u;
  uint guest_x = x_subunit / sx;
  uint guest_y = y / sy;
  uint subunit = (x_subunit - guest_x * sx) * sy + y - guest_y * sy;
  uint address = TiledRGBA8ByteOffset(guest_x << 2u, guest_y, GUEST_PITCH) * sx * sy +
                 (subunit << 4u);
#else
  uint address = TiledRGBA8ByteOffset(x, y, GUEST_PITCH);
#endif
  UVec4 data = LOAD_SOURCE((GUEST_OFFSET + address) >> 4u);
  uint endian = (FLAGS >> 2u) & 3u;
  if (endian == 1u || endian == 2u) {
    data = ((data & 0x00FF00FFu) << 8u) | ((data & 0xFF00FF00u) >> 8u);
  }
  if (endian >= 2u) {
    data = (data << 16u) | (data >> 16u);
  }
  return data;
}

void LoadDirectRGBA8(uint x, uint y) {
  // Reuse the legacy vectorized tile reads. Only the image stores need scalar coordinates.
  if (x >= WIDTH || y >= HEIGHT) return;
  UVec4 data = LoadRGBA8Subunit(x, y);
  UNROLL for (uint lane = 0u; lane < 4u; ++lane) {
    uint px = x + lane;
    if (px < WIDTH) {
      uint packed = data[lane];
      UVec4 bytes = (UVec4(packed, packed, packed, packed) >>
                     UVec4(0u, 8u, 16u, 24u)) & 255u;
      STORE_IMAGE(px, y, FVec4(bytes) * (1.0 / 255.0));
    }
  }
}
