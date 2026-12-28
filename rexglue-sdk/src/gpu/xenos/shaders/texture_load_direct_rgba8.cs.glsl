#version 450
#extension GL_GOOGLE_include_directive : require
#define UVec4 uvec4
#define FVec4 vec4
#define UNROLL
layout(push_constant) uniform Constants {
  uint flags;
  uint guest_offset;
  uint guest_pitch;
  uint ignored_z;
  uint width;
  uint height;
} load_constants;
layout(set = 1, binding = 0, std430) readonly buffer Source { uvec4 source_data[]; };
layout(set = 0, binding = 0, rgba8) writeonly uniform image2D image_data;
#define FLAGS load_constants.flags
#define GUEST_OFFSET load_constants.guest_offset
#define GUEST_PITCH load_constants.guest_pitch
#define WIDTH load_constants.width
#define HEIGHT load_constants.height
#define LOAD_SOURCE(x) source_data[x]
#define STORE_IMAGE(x, y, v) imageStore(image_data, ivec2(x, y), v)
#include "texture_load_direct_rgba8.inc"

layout(local_size_x = 8, local_size_y = 16) in;
void main() {
  LoadDirectRGBA8(gl_GlobalInvocationID.x << 2u, gl_GlobalInvocationID.y);
}
