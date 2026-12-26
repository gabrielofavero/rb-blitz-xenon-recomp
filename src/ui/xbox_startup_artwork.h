// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <rex/ui/image_texture.h>
#include <rex/ui/ui_system.h>

namespace rb_blitz::ui {

// Owns the full-screen artwork between the Xbox shell and the first guest frame.
class XboxStartupArtwork final : public rex::ui::DialogBase {
 private:
  struct Tile {
    std::uint32_t x, y, width, height;
    std::unique_ptr<rex::ui::ImageTexture> texture;
  };

  bool Draw(ImGuiIO& io) override;
  bool Load(bool high_density);

  std::vector<Tile> tiles_;
  std::uint32_t width_ = 0;
  std::uint32_t height_ = 0;
  bool finished_ = false;
};

}  // namespace rb_blitz::ui
