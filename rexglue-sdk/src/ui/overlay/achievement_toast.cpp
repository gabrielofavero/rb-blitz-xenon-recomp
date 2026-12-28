#include "ui/overlay/achievement_toast.h"
#include <imgui.h>

#include <algorithm>
#include <string>

#include <rex/ui/style.h>

namespace rex::ui {

AchievementToastDialog::AchievementToastDialog(const ModuleOverlayContext& context)
    : AchievementNotificationDialog(context), icon_cache_(context.achievements) {}

AchievementToastDialog::~AchievementToastDialog() {}

void AchievementToastDialog::Push(const Achievement& achievement) {
  std::lock_guard<std::mutex> lock(mutex_);
  queue_.push_back({achievement, std::chrono::steady_clock::now()});
}

bool AchievementToastDialog::NeedsContinuousPaint() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !queue_.empty();
}

bool AchievementToastDialog::Draw(ImGuiIO& io) {
  auto now = std::chrono::steady_clock::now();

  PendingToast toast;
  f32 age = 0.0f;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!queue_.empty()) {
      auto& visible_since = queue_.front().visible_since;
      if (!visible_since) {
        visible_since = now;
      }
      age = std::chrono::duration<f32>(now - *visible_since).count();
      if (age >= kDisplaySeconds) {
        queue_.pop_front();
      } else {
        break;
      }
    }
    if (queue_.empty()) {
      return true;
    }
    toast = queue_.front();
  }

  f32 alpha = 1.0f;
  if (age < 0.3f)
    alpha = age / 0.3f;
  else if (age > kDisplaySeconds - 0.5f)
    alpha = (kDisplaySeconds - age) / 0.5f;
  alpha = std::max(0.0f, std::min(1.0f, alpha));

  const Style& style = ui_.GetStyle();
  const Metrics& metrics = style.metrics;
  const ToastStyle& s = style.toast;
  const f32 pad = metrics.toast_padding;
  const f32 available_width = io.DisplaySize.x - pad * 2;
  f32 scale = s.themed && s.size_scale ? s.size_scale() : 1.0f;
  if (!(scale > 0.0f) ||
      (scale > 1.0f && (metrics.toast_width * scale > available_width ||
                        metrics.toast_stack_height * scale + pad > io.DisplaySize.y))) {
    scale = 1.0f;
  }
  const f32 w = std::max(1.0f, std::min(metrics.toast_width * scale, available_width));
  const f32 x = io.DisplaySize.x < io.DisplaySize.y ? (io.DisplaySize.x - w) * 0.5f
                                                   : io.DisplaySize.x - w - pad;
  const f32 h = metrics.toast_height * scale;
  ImGui::SetNextWindowPos(
      ImVec2(x, io.DisplaySize.y - metrics.toast_stack_height * scale - pad),
      ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(metrics.window_alpha.toast * alpha);

  ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoNav |
                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                           ImGuiWindowFlags_NoInputs;
  auto faded = [alpha](Color c) { return ToImVec4(c.WithAlpha(c.a * alpha)); };

  if (s.themed) {
    // Keep the bounded footprint, centered at the bottom on portrait surfaces. Draw
    // inside it so decorative rails never enlarge the notification or take input.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, metrics.toast_rounding * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, s.background);
    if (ImGui::Begin("##ach_toast", nullptr, flags)) {
      const ImVec2 pos = ImGui::GetWindowPos();
      const ImVec2 size = ImGui::GetWindowSize();
      auto* draw = ImGui::GetWindowDrawList();
      draw->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y));
      for (int rail = 0; rail < 3; ++rail) {
        const float inset = (2.0f + 3.0f * rail) * scale;
        const ImVec2 lo(pos.x + inset, pos.y + inset);
        const ImVec2 hi(pos.x + size.x - inset, pos.y + size.y - inset);
        const auto stroke = [&](ImVec4 color, float opacity, float thickness) {
          color.w *= opacity;
          draw->AddRect(lo, hi, ImGui::GetColorU32(faded(FromImVec4(color))),
                        std::max(1.0f, (metrics.toast_rounding - rail * 2.0f) * scale),
                        0, thickness * scale);
        };
        stroke(s.border, 0.12f, 5.0f);
        stroke(s.border, 0.22f, 3.0f);
        stroke(s.border, 0.70f, 1.8f);
        stroke(s.border_highlight, 1.0f, 0.7f);
      }

      float text_x = pos.x + 14.0f * scale;
      if (auto* icon = icon_cache_.GetIcon(toast.achievement)) {
        const float icon_size = std::min(metrics.icon_size, 44.0f) * scale;
        const float icon_y = pos.y + (size.y - icon_size) * 0.5f;
        draw->AddImage(icon->GetTexture(), ImVec2(text_x, icon_y),
                       ImVec2(text_x + icon_size, icon_y + icon_size),
                       ImVec2(0, 0), ImVec2(1, 1),
                       ImGui::GetColorU32(ImVec4(1, 1, 1, alpha)));
        text_x += icon_size + 10.0f * scale;
      }
      const float right = pos.x + size.x - 14.0f * scale;
      const float heading_y = pos.y + 16.0f * scale;
      // Reserve gamerscore on the heading row, leaving a full row for the name.
      // Both fonts reuse the atlas baked before renderer upload.
      ImGui::PushFont(s.heading_font ? s.heading_font : s.font, 15.0f * scale);
      const std::string score = std::to_string(toast.achievement.gamerscore) + "G";
      const float score_width = ImGui::CalcTextSize(score.c_str()).x;
      draw->AddText(ImVec2(right - score_width, heading_y),
                    ImGui::GetColorU32(faded(FromImVec4(s.muted_text))), score.c_str());
      const ImVec4 heading_clip(text_x, pos.y, right - score_width - 8.0f * scale,
                                pos.y + size.y);
      draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                    ImVec2(text_x, heading_y), ImGui::GetColorU32(faded(s.title)),
                    "Achievement Unlocked", nullptr, 0.0f, &heading_clip);
      ImGui::PopFont();

      ImGui::PushFont(s.font, 18.0f * scale);
      std::string label = toast.achievement.label;
      if (!label.empty() && ImGui::CalcTextSize(label.c_str()).x > right - text_x) {
        // Trim whole UTF-8 codepoints, keeping long names within the same panel.
        do {
          size_t end = label.size() - 1;
          while (end > 0 && (static_cast<unsigned char>(label[end]) & 0xC0) == 0x80)
            --end;
          label.resize(end);
        } while (!label.empty() &&
                 ImGui::CalcTextSize((label + "...").c_str()).x > right - text_x);
        label += "...";
      }
      const ImVec4 label_clip(text_x, pos.y, right, pos.y + size.y);
      draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                    ImVec2(text_x, pos.y + 35.0f * scale),
                    ImGui::GetColorU32(faded(s.text)), label.c_str(), nullptr, 0.0f, &label_clip);
      ImGui::PopFont();
      draw->PopClipRect();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return true;
  }


  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, metrics.toast_rounding);
  ImGui::PushStyleColor(ImGuiCol_Text, faded(s.text));
  if (ImGui::Begin("##ach_toast", nullptr, flags)) {
    const auto* icon = icon_cache_.GetIcon(toast.achievement);
    if (icon) {
      ImGui::Image(icon->GetTexture(), ImVec2(metrics.icon_size, metrics.icon_size));
      ImGui::SameLine();
    }

    ImGui::BeginGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, faded(s.title));
    ImGui::TextUnformatted("Achievement Unlocked");
    ImGui::PopStyleColor();
    ImGui::TextUnformatted(toast.achievement.label.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled(" (%dG)", static_cast<int>(toast.achievement.gamerscore));
    ImGui::EndGroup();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  return true;
}

}  // namespace rex::ui
