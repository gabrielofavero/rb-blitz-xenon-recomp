// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "ui/portrait_menu.h"

namespace rb_blitz::ui::download_queue {

inline constexpr int kVisibleRows = 4;
inline constexpr int kRingSteps = 20;
inline constexpr float kPortraitContentInset = 12;
inline constexpr float kPortraitActionSize = 34;
inline constexpr float kPortraitRowTitleTop = 25;
inline constexpr float kPortraitRowTitleHeight = 28;
inline constexpr float kPortraitArtistGap = 3;
inline constexpr float kPortraitArtistLine = 13;

struct Layout {
  bool portrait;
  float width;
  float top;
  float row_height;

  float FrameWidth() const { return width + (portrait ? 2 * kPortraitContentInset + 2 : 54); }
  float FrameHeight() const { return portrait ? 410.f : 432.f; }
  float TitleZ() const { return portrait ? 169.f : 177.f; }
  float ActionHeight() const { return portrait ? kPortraitActionSize : 34.f; }
  static constexpr float kBackZ = -181.f;
  float Left() const { return -width / 2; }
  float Bottom() const { return top - kVisibleRows * row_height; }
  float RailHeight() const { return top - Bottom() - 6; }
  float RowWidth() const { return width - 10; }
  float RowActionSize() const { return std::clamp(width * .18f, 28.f, kPortraitActionSize); }
  float ToggleX() const { return portrait ? Left() + 7 + RowActionSize() / 2 : width / 2 - 99; }
  float CancelX() const { return width / 2 - (portrait ? 12 + RowActionSize() / 2 : 37); }
  float TitleX() const { return portrait ? ToggleX() + RowActionSize() / 2 + 7 : Left() + 19; }
  float TitleWidth() const { return portrait ? CancelX() - RowActionSize() / 2 - 8 - TitleX() : width * .39f; }
  float ProgressX() const { return Left() + width * .43f; }
  float ProgressWidth() const { return ToggleX() - ProgressX() - 72; }
};

inline Layout Geometry(bool portrait, float aspect) {
  const float width = std::min(PortraitLibraryWidth(aspect), 270.f) - 2 * kPortraitContentInset;
  return {portrait, portrait ? width : 752.f,
          portrait ? 140.f : 134.f, portrait ? 63.f : 62.f};
}

struct Row {
  std::uint64_t id;
  std::string title;
  std::string artist;
  std::string status;
  std::string timestamp;
  int percent;
  bool active;
  bool downloading;
};

struct View {
  std::vector<Row> rows;
  std::uint32_t structure = 0;
  bool history = false;

  void Update(std::vector<Row> next, bool past) {
    if (history != past || !std::ranges::equal(rows, next, {}, &Row::id, &Row::id))
      ++structure;
    rows = std::move(next);
    history = past;
  }
};

// The guest's provider read and native list draw use the same row identities.
inline View& CurrentView() {
  static thread_local View view;
  return view;
}

}  // namespace rb_blitz::ui::download_queue
