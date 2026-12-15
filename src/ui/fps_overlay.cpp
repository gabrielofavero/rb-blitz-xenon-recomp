// SPDX-License-Identifier: GPL-2.0-only
#include "ui/fps_overlay.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <rex/gpu/graphics_system.h>
#include <rex/ui/ui_system.h>

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
#include "hooks/render_settings.h"
#endif
#if defined(RB_BLITZ_IOS)
#include "platform/mobile_window_geometry.h"
#endif
#include "settings/runtime_settings.h"
#include "ui/portrait_viewport.h"

namespace rb_blitz::ui::fps {
namespace {

class FpsOverlay final : public rex::ui::DialogBase {
 public:
  bool NeedsContinuousPaint() const override { return settings::title::fps_counter.Get() != "off"; }

  bool Draw(ImGuiIO& io) override {
    const auto position = settings::title::fps_counter.Get();
    const ImVec2 display = io.DisplaySize;
    if (position == "off" || display.x <= 0 || display.y <= 0) return true;

    const auto* graphics = REX_INTERFACE(rex::gpu::IGraphicsSystem);
    if (!graphics) return true;
    const auto stats = graphics->GetFrameStats();
    if (!stats.frame_count) return true;

    const auto viewport = CurrentPortraitViewport();
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    const auto internal = settings::CurrentInternalRenderSize();
    if (internal.width <= 0 || internal.height <= 0) return true;
    char resolution[32];
#if defined(RB_BLITZ_IOS)
    std::snprintf(resolution, sizeof(resolution), "T: %dx%d", internal.width, internal.height);
    char drawable[32]{};
    const auto geometry = platform::CurrentMobileWindowGeometry();
    if (geometry.version)
      std::snprintf(drawable, sizeof(drawable), "D: %dx%d", geometry.drawable_width,
                    geometry.drawable_height);
#else
    std::snprintf(resolution, sizeof(resolution), "%d x %d", internal.width, internal.height);
#endif
#endif

    ImVec2 safe_min(0, 0), safe_max = display;
    if (viewport.width > 0 && viewport.height > 0 &&
        viewport.safe_width > 0 && viewport.safe_height > 0 &&
        std::abs(viewport.width / viewport.height - display.x / display.y) <= .02f) {
      const float x = display.x / viewport.width, y = display.y / viewport.height;
      safe_min = {viewport.safe_x * x, viewport.safe_y * y};
      safe_max = {(viewport.safe_x + viewport.safe_width) * x,
                  (viewport.safe_y + viewport.safe_height) * y};
    }

    char label[32];
    std::snprintf(label, sizeof(label), "%.0f FPS", stats.fps);
    const float scale = std::clamp(std::min(display.x, display.y) / 720.f, .8f, 1.5f);
    const float margin = 12.f * scale;
    const float top_margin = 4.f * scale;
    const ImVec2 padding(7.f * scale, 4.f * scale);
    const float font_size = 16.f * scale;
    ImFont* font = ImGui::GetFont();
    ImVec2 text = font->CalcTextSizeA(font_size, FLT_MAX, 0, label);
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    const auto resolution_text = font->CalcTextSizeA(font_size, FLT_MAX, 0, resolution);
    const float second_line = text.y + 2.f * scale;
    text.x = std::max(text.x, resolution_text.x);
    text.y = second_line + resolution_text.y;
#endif
#if defined(RB_BLITZ_IOS)
    const float third_line = text.y + 2.f * scale;
    if (drawable[0]) {
      const auto drawable_text = font->CalcTextSizeA(font_size, FLT_MAX, 0, drawable);
      text.x = std::max(text.x, drawable_text.x);
      text.y = third_line + drawable_text.y;
    }
#endif
    const ImVec2 size(text.x + padding.x * 2, text.y + padding.y * 2);
    if (size.x + margin * 2 > safe_max.x - safe_min.x ||
        size.y + margin * 2 > safe_max.y - safe_min.y) return true;

    const bool right = position == "top_right" || position == "bottom_right";
    const bool bottom = position == "bottom_left" || position == "bottom_right";
    // In portrait, a centered camera cutout leaves the upper corners clear.
    // Keep the landscape safe insets for cutouts and desktop menu bars.
    const float top = display.x < display.y ? top_margin : safe_min.y + margin;
    const ImVec2 origin(right ? safe_max.x - margin - size.x : safe_min.x + margin,
                        bottom ? safe_max.y - margin - size.y : top);

    // Keep the counter behind other host UI and outside ImGui's input handling.
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y},
                        IM_COL32(0, 0, 0, 190), 4.f * scale);
    draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y},
                  IM_COL32_WHITE, label);
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y + second_line},
                  IM_COL32_WHITE, resolution);
#endif
#if defined(RB_BLITZ_IOS)
    if (drawable[0])
      draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y + third_line},
                    IM_COL32_WHITE, drawable);
#endif
    return true;
  }
};
}  // namespace

std::unique_ptr<rex::ui::IDialog> CreateOverlay() {
  return std::make_unique<FpsOverlay>();
}
}  // namespace rb_blitz::ui::fps
