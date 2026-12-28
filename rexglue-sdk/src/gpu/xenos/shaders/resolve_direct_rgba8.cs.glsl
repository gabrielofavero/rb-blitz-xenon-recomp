#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

layout(local_size_x = 16, local_size_y = 4) in;
layout(push_constant) uniform ResolveConstants {
  uvec2 source_origin;
  uvec2 extent;
  uvec2 dest_origin;
  uint dest_pitch_tiles;
  uint dest_base_bytes;
  uvec2 scale;
  uvec2 fill;
  uint flags;
#ifdef REX_DIRECT_WRITE_THROUGH
  uint texture_width;
  uint texture_height;
#endif
} constants;
layout(std430, set = 0, binding = 0) writeonly buffer Destination { uvec4 pixels[]; } destination;
#ifdef REX_MATERIALIZE_SCALED_RESOLVE
layout(rgba8, set = 1, binding = 0) readonly uniform image2D source;
#define FETCH_COLOR(pixel, sample_index) imageLoad(source, ivec2(pixel))
#elif defined(MULTISAMPLED)
layout(set = 1, binding = 0) uniform texture2DMS source;
#define FETCH_COLOR(pixel, sample_index) texelFetch(source, ivec2(pixel), int(sample_index))
#else
layout(set = 1, binding = 0) uniform texture2D source;
#define FETCH_COLOR(pixel, sample_index) texelFetch(source, ivec2(pixel), 0)
#endif
#define uint2 uvec2
#define uint4 uvec4
#define float4 vec4
#define dest destination.pixels
#ifdef REX_DIRECT_WRITE_THROUGH
layout(rgba8, set = 2, binding = 0) writeonly uniform image2D native_image;

void WriteThroughRGBA8(uvec2 pixel, uvec4 packed) {
  if (pixel.y >= constants.texture_height) return;
  for (uint lane = 0u; lane < 4u; ++lane) {
    uint x = pixel.x + lane;
    if (x < constants.texture_width) {
      uvec4 bytes = (uvec4(packed[lane]) >> uvec4(0u, 8u, 16u, 24u)) & 255u;
      imageStore(native_image, ivec2(x, pixel.y), vec4(bytes) * (1.0 / 255.0));
    }
  }
}
#define WRITE_THROUGH_RGBA8(pixel, rgba) WriteThroughRGBA8(pixel, rgba)
#define REX_DEFER_CANONICAL_RESOLVE
#endif
#include "resolve_direct_rgba8.inc"

void main() {
  ResolvePixelGroup(gl_GlobalInvocationID.xy);
}
