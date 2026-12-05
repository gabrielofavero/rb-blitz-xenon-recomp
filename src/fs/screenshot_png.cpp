// SPDX-License-Identifier: GPL-2.0-only
#include "fs/screenshots.h"

#include <SDL3/SDL.h>

#include <limits>
#include <memory>

namespace rb_blitz::screenshots {

std::vector<uint8_t> EncodeScreenshotPng(uint32_t width, uint32_t height, size_t stride,
                                         std::span<uint8_t> pixels, std::string& error) {
  const auto max = std::numeric_limits<int>::max();
  const auto row_bytes = uint64_t(width) * 4;
  if (!width || !height || row_bytes > max || height > max || stride > max || stride < row_bytes ||
      row_bytes > pixels.size() || (height - 1) > (pixels.size() - row_bytes) / stride) {
    error = "invalid screenshot dimensions or pixels";
    return {};
  }

  // The presenter supplies RGBX. SDL converts X to opaque alpha for the PNG.
  const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
      SDL_CreateSurfaceFrom(int(width), int(height), SDL_PIXELFORMAT_RGBX32,
                            pixels.data(), int(stride)), SDL_DestroySurface);
  const std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> stream(SDL_IOFromDynamicMem(), SDL_CloseIO);
  if (!surface || !stream || !SDL_SavePNG_IO(surface.get(), stream.get(), false)) {
    error = SDL_GetError();
    return {};
  }
  const auto size = SDL_TellIO(stream.get());
  const auto* data = static_cast<const uint8_t*>(SDL_GetPointerProperty(SDL_GetIOProperties(stream.get()),
      SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr));
  if (size <= 0 || !data) {
    error = "empty screenshot PNG";
    return {};
  }
  error.clear();
  return {data, data + size};
}

}  // namespace rb_blitz::screenshots
