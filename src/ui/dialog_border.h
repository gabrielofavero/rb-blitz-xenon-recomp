// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <initializer_list>

#include <imgui.h>
#include <rex/ui/style.h>

namespace rb_blitz::ui {

inline void DrawDialogBorder(ImDrawList& draw, ImVec2 position, ImVec2 size, float scale,
                             const rex::ui::ToastStyle& theme) {
  for (int rail = 0; rail < 3; ++rail) {
    const float inset = (2 + rail * 3) * scale;
    const ImVec2 lo(position.x + inset, position.y + inset);
    const ImVec2 hi(position.x + size.x - inset, position.y + size.y - inset);
    const float rounding = (8 - rail * 2) * scale;
    for (float stroke : {5.f, 3.f, 1.8f}) {
      auto color = theme.border;
      color.w *= stroke == 5 ? .12f : stroke == 3 ? .22f : .7f;
      draw.AddRect(lo, hi, ImGui::GetColorU32(color), rounding, 0, stroke * scale);
    }
    draw.AddRect(lo, hi, ImGui::GetColorU32(theme.border_highlight), rounding, 0, .7f * scale);
  }
}

}  // namespace rb_blitz::ui
