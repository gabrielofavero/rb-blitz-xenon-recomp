struct ResolveConstants {
  uint2 source_origin;
  uint2 extent;
  uint2 dest_origin;
  uint dest_pitch_tiles;
  uint dest_base_bytes;
  uint2 scale;
  uint2 fill;
  uint flags;
#ifdef REX_DIRECT_WRITE_THROUGH
  uint image_width;
  uint image_height;
#endif
};

cbuffer RootConstants : register(b0) { ResolveConstants constants; };
RWBuffer<uint4> dest : register(u0);
#ifdef MULTISAMPLED
Texture2DMS<float4> source : register(t0);
#define FETCH_COLOR(pixel, sample_index) source.Load(int2(pixel), int(sample_index))
#else
Texture2D<float4> source : register(t0);
#define FETCH_COLOR(pixel, sample_index) source.Load(int3(pixel, 0))
#endif
#ifdef REX_DIRECT_WRITE_THROUGH
RWTexture2D<float4> resolved_image : register(u1);

void WRITE_THROUGH_RGBA8(uint2 pixel, uint4 rgba) {
  // Guest resolve storage can be padded past the logical image.
  if (pixel.y >= constants.image_height) {
    return;
  }
  [unroll]
  for (uint lane = 0u; lane < 4u; ++lane) {
    if (pixel.x + lane < constants.image_width) {
      uint packed = rgba[lane];
      resolved_image[pixel + uint2(lane, 0u)] =
          float4((packed >> uint4(0u, 8u, 16u, 24u)) & 255u) * (1.0f / 255.0f);
    }
  }
}
#endif
#include "resolve_direct_rgba8.inc"

[numthreads(16, 4, 1)]
void main(uint3 thread_id : SV_DispatchThreadID) {
  ResolvePixelGroup(thread_id.xy);
}
