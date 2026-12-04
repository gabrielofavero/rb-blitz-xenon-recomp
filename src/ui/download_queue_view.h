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

struct Layout {
  bool portrait;
  float width;
  float top;
  float row_height;

  float Left() const { return -width / 2; }
  float Bottom() const { return top - kVisibleRows * row_height; }
  float RailHeight() const { return top - Bottom() - 6; }
  float RowWidth() const { return width - 10; }
  float ToggleX() const { return portrait ? Left() + 25 : width / 2 - 99; }
  float CancelX() const { return width / 2 - (portrait ? 29 : 37); }
  float TitleX() const { return Left() + (portrait ? 48 : 19); }
  float TitleWidth() const { return portrait ? CancelX() - TitleX() - 19 : width * .39f; }
  float ProgressX() const { return Left() + width * .43f; }
  float ProgressWidth() const { return ToggleX() - ProgressX() - 72; }
};

inline Layout Geometry(bool portrait, float aspect) {
  return {portrait, portrait ? std::min(PortraitLibraryWidth(aspect), 270.f) : 752.f,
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
