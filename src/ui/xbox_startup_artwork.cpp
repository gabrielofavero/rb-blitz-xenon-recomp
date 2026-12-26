// SPDX-License-Identifier: GPL-2.0-only
#include "ui/xbox_startup_artwork.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include <rex/gpu/graphics_presentation.h>
#include <rex/logging/log_category.h>
#include <rex/module.h>
#include <rex/platform/file.h>

#include "diag/shader_trace.h"
#include "platform/image_decode.h"

namespace rb_blitz::ui {
namespace {

// ImageTexture accepts up to 512 pixels per side. The one-pixel gutters
// duplicate adjacent pixels so linear filtering stays continuous across tiles.
constexpr int kTileSide = 510;

}  // namespace

bool XboxStartupArtwork::Load(bool high_density) {
  const auto path = rex::platform::GetExecutableFolder() / "Assets" /
                    (high_density ? "StartupArtwork.scale-200.png" : "StartupArtwork.png");
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return false;
  const auto size = file.tellg();
  if (size <= 0 || size > 12 * 1024 * 1024) return false;
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
  std::vector<std::uint8_t> pixels;
  std::string error;
  if (!platform::DecodeImageRgba(bytes.data(), bytes.size(), 3840, &pixels,
                                 &width_, &height_, &error)) {
    REXLOG_WARN("xbox_startup_artwork: {}", error);
    return false;
  }

  const int width = static_cast<int>(width_);
  const int height = static_cast<int>(height_);
  std::vector<Tile> tiles;
  std::vector<std::uint8_t> tile_pixels;
  for (int y = 0; y < height; y += kTileSide) {
    for (int x = 0; x < width; x += kTileSide) {
      const int w = std::min(kTileSide, width - x);
      const int h = std::min(kTileSide, height - y);
      tile_pixels.resize(static_cast<std::size_t>(w + 2) * (h + 2) * 4);
      for (int row = -1; row <= h; ++row) {
        const int source_y = std::clamp(y + row, 0, height - 1);
        for (int col = -1; col <= w; ++col) {
          const int source_x = std::clamp(x + col, 0, width - 1);
          const auto source = (static_cast<std::size_t>(source_y) * width + source_x) * 4;
          const auto destination = (static_cast<std::size_t>(row + 1) * (w + 2) + col + 1) * 4;
          std::copy_n(pixels.data() + source, 4, tile_pixels.data() + destination);
        }
      }
      auto texture = rex::ui::ImageTexture::Create(w + 2, h + 2, tile_pixels);
      if (!texture) return false;
      tiles.push_back({static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                       static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h),
                       std::move(*texture)});
    }
  }
  tiles_ = std::move(tiles);
  REXLOG_INFO("xbox_startup_artwork: prepared {}x{}", width_, height_);
  return true;
}

bool XboxStartupArtwork::Draw(ImGuiIO& io) {
  if (finished_) return true;
  auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  if ((presentation && presentation->GetPresentationState().guest_output_refresh > 0) ||
      diag::shader_trace::NativeSplashReady()) {
    tiles_.clear();
    finished_ = true;
    REXLOG_INFO("xbox_startup_artwork: handed off to guest output");
    return true;
  }
  if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return true;
  if (tiles_.empty()) {
    const bool high_density = io.DisplaySize.x * io.DisplayFramebufferScale.x > 1920.0f ||
                              io.DisplaySize.y * io.DisplayFramebufferScale.y > 1080.0f;
    if (!(high_density && Load(true)) && !Load(false)) {
      finished_ = true;
      REXLOG_WARN("xbox_startup_artwork: could not prepare packaged artwork");
      return true;
    }
  }
  const float scale = std::min(io.DisplaySize.x / width_, io.DisplaySize.y / height_);
  const float left = (io.DisplaySize.x - width_ * scale) * 0.5f;
  const float top = (io.DisplaySize.y - height_ * scale) * 0.5f;
  auto* draw = ImGui::GetBackgroundDrawList();
  draw->AddRectFilled({0, 0}, io.DisplaySize, IM_COL32_BLACK);
  for (const auto& tile : tiles_) {
    const float u = 1.0f / (tile.width + 2);
    const float v = 1.0f / (tile.height + 2);
    draw->AddImage(tile.texture->GetTexture(), {left + tile.x * scale, top + tile.y * scale},
                   {left + (tile.x + tile.width) * scale, top + (tile.y + tile.height) * scale},
                   {u, v}, {1.0f - u, 1.0f - v});
  }
  return true;
}

}  // namespace rb_blitz::ui
