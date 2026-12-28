// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstring>
#include <rex/bit.h>
#include <rex/types.h>
#include <rex/xenos/texture.h>
#include <rex/xenos/format.h>
namespace rex::gpu::texture_conversion {
// Whether the guest format stores 32-bit-per-component data that isn't
// floating-point, so it needs to be converted for a host texture (see the k_32
// comment in host_formats_). The num_format bit of the fetch constant tells
// whether such data is a fraction or an integer.
inline bool IsNonFloat32bpcFormat(xenos::TextureFormat format) {
  return format == xenos::TextureFormat::k_32 || format == xenos::TextureFormat::k_32_32 ||
         format == xenos::TextureFormat::k_32_32_32_32;
}

// Converts the 32-bit components of a big-endian guest texture region to the
// floating-point values a shader sampling it on the console would receive (used
// for the guest formats that aren't floating-point, such as 0.32 fixed-point and
// 32-bit integer ones), using the same math as the vertex fetch and the memory
// export for such formats. The conversion is done in-place for each component
// without any assumptions about the layout (tiling, mip packing and so on), as it
// doesn't change it - so the load shaders can still be used to load the converted
// data.
inline void ConvertNonFloatGuestRange(const u8* source, u8* destination, u32 size_bytes,
                               xenos::Endian endianness, bool is_signed, bool is_integer) {
  std::memcpy(destination, source, size_bytes);
  u32 component_count = size_bytes >> 2;
  u32* destination_components = reinterpret_cast<u32*>(destination);
  for (u32 i = 0; i < component_count; ++i) {
    // Store the floating-point bits in the byte order of the guest data, since
    // the load shaders apply the endianness conversion from the load constant
    // to what they read.
    u32 guest_value = xenos::GPUSwap(destination_components[i], endianness);
    float converted_value;
    if (is_integer) {
      // Integer - the value reaches the shaders as it is, not scaled to the
      // normalized range, just like in the is_integer mode of the vertex fetch
      // and the unsigned integer and the signed integer surface number formats
      // of the memory export, so the game applies any scaling it needs itself.
      converted_value = is_signed ? float(i32(guest_value)) : float(guest_value);
    } else if (is_signed) {
      // Signed repeating fraction (the only mode supported for textures,
      // kZeroClampMinusOne) - 1 / (2^31 - 1), with the most negative value
      // rounded to -1 as float32, so no clamping is needed.
      converted_value = float(i32(guest_value)) * (1.0f / 2147483647.0f);
    } else {
      // Unsigned repeating fraction - 1 / (2^32 - 1).
      converted_value = float(guest_value) * (1.0f / 4294967295.0f);
    }
    u32 converted_value_bits;
    std::memcpy(&converted_value_bits, &converted_value, sizeof(converted_value_bits));
    destination_components[i] = xenos::GPUSwap(converted_value_bits, endianness);
  }
}



}
