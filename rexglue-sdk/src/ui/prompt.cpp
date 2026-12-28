#include "ui/prompt.h"

#include <format>
#include <algorithm>
#include <rex/ui/style.h>

#include <imgui.h>

#include <rex/string/text.h>

namespace rex::ui {

namespace {

constexpr u32 kDefaultTextCapacity = 1024;

}  // namespace

PromptDialog::PromptDialog(PromptConfig config, PromptDone done, const Style* style)
    : style_(style), config_(std::move(config)), done_(std::move(done)) {
  if (config_.title.empty()) {
    if (config_.text_input && !config_.body.empty()) {
      config_.title = std::move(config_.body);
      config_.body.clear();
    } else {
      config_.title = config_.text_input ? "Keyboard Input" : "Message Box";
    }
  }
  if (config_.text_input) {
    buttons_ = {"OK", "Cancel"};
    buffer_.assign((config_.max_length != 0 ? config_.max_length : kDefaultTextCapacity) + 1, '\0');
    string::CopyTruncating(buffer_.data(), config_.default_text, buffer_.size());
  } else {
    buttons_ = config_.buttons.empty() ? std::vector<std::string>{"OK"} : config_.buttons;
  }
  label_ = std::format("{}###prompt{}", config_.title, reinterpret_cast<u64>(this));
}

PromptDialog::~PromptDialog() {
  if (keyboard_requested_ && style_ && style_->keyboard.dismiss_keyboard) {
    style_->keyboard.dismiss_keyboard();
  }
  Complete({});
}

void PromptDialog::Complete(PromptResult result) {
  done_(std::move(result));
}

void PromptDialog::Choose(u32 button, std::string text) {
  Complete(PromptResult{.canceled = false, .button = button, .text = std::move(text)});
  closing_ = true;
}

std::string PromptDialog::GetText() const {
  return std::string(buffer_.data());
}

void PromptDialog::DrawButtons() {
  for (size_t index = 0; index < buttons_.size(); ++index) {
    if (index != 0) {
      ImGui::SameLine();
    }
    if (ImGui::Button(std::format("{}##{}", buttons_[index], index).c_str())) {
      ImGui::CloseCurrentPopup();
      Choose(static_cast<u32>(index), {});
      return;
    }
  }
}

void PromptDialog::DrawInput() {
  const bool entered = ImGui::InputText("##body", buffer_.data(), buffer_.size(),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
  bool accepted = entered;
  if (ImGui::Button("OK")) {
    accepted = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    ImGui::CloseCurrentPopup();
    Complete({});
    closing_ = true;
    return;
  }
  if (accepted) {
    ImGui::CloseCurrentPopup();
    Choose(0, GetText());
  }
}

bool PromptDialog::Draw(ImGuiIO& io) {
  (void)io;
  bool first_draw = false;
  if (!opened_) {
    ImGui::OpenPopup(label_.c_str());
    opened_ = true;
    first_draw = true;
  }
  if (config_.text_input && style_ && style_->keyboard.enabled) {
    return DrawThemed(io, first_draw);
  }
  if (!ImGui::BeginPopupModal(label_.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    Complete({});
    closing_ = true;
    return false;
  }
  if (!config_.body.empty()) {
    ImGui::TextWrapped("%s", config_.body.c_str());
  }
  if (first_draw) {
    ImGui::SetKeyboardFocusHere();
  }
  if (config_.text_input) {
    DrawInput();
  } else {
    DrawButtons();
  }
  ImGui::Spacing();
  ImGui::EndPopup();
  return !closing_;
}

bool PromptDialog::DrawThemed(ImGuiIO& io, bool first_draw) {
    const auto& theme = style_->keyboard;
    const auto pad = theme.sample_controller ? theme.sample_controller() : KeyboardControllerSample{};
    const auto action = controller_.Update(pad);
    // DisplaySize is already in DPI-independent units. Portrait dialogs use
    // the phone width, leaving room below for the platform keyboard.
    const bool portrait = io.DisplaySize.x < io.DisplaySize.y;
    const float scale = std::clamp(
        std::min(io.DisplaySize.y / 720.0f, io.DisplaySize.x / (portrait ? 384.0f : 960.0f)),
        0.5f, 1.75f);
    const float width = portrait ? io.DisplaySize.x - 32.0f * scale :
        std::min(480.0f * scale, io.DisplaySize.x - 32.0f * scale);
    ImGui::PushFont(theme.font, 18.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30.0f * scale, 28.0f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(12.0f * scale, 10.0f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * scale, (portrait ? 13.0f : 6.0f) * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, theme.layered_border ? 0.0f : 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme.background);
    ImGui::PushStyleColor(ImGuiCol_Border, theme.border);
    ImGui::PushStyleColor(ImGuiCol_Text, theme.text);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme.input);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme.secondary);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme.input);
    ImGui::PushStyleColor(ImGuiCol_Button, theme.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme.accent_hovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme.accent_active);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, theme.accent_active);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, theme.accent_hovered);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, theme.dim);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * (portrait ? 0.38f : 0.5f)),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::BeginPopupModal(label_.c_str(), nullptr, flags)) {
      const ImVec2 pos = ImGui::GetWindowPos();
      if (theme.layered_border) {
        const ImVec2 size = ImGui::GetWindowSize();
        auto* draw = ImGui::GetWindowDrawList();
        // Borders extend into window padding, outside the default content clip.
        // All three rails and their glow stay inside this existing modal.
        draw->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y));
        for (int rail = 0; rail < 3; ++rail) {
          const float inset = (6.0f + 6.0f * rail) * scale;
          const ImVec2 lo(pos.x + inset, pos.y + inset);
          const ImVec2 hi(pos.x + size.x - inset, pos.y + size.y - inset);
          const float rounding = (7.0f - 2.0f * rail) * scale;
          const auto stroke = [&](ImVec4 color, float alpha, float thickness) {
            color.w *= alpha;
            draw->AddRect(lo, hi, ImGui::GetColorU32(color), rounding, 0, thickness * scale);
          };
          stroke(theme.border, 0.12f, 12.0f);
          stroke(theme.border, 0.22f, 7.0f);
          stroke(theme.border, 0.70f, 3.5f);
          stroke(theme.border_highlight, 1.0f, 1.0f);
        }
        draw->PopClipRect();
      }
      const auto center_text = [](const char* text) {
        const float available = ImGui::GetContentRegionAvail().x;
        const float text_width = ImGui::CalcTextSize(text).x;
        if (text_width < available) {
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - text_width) * 0.5f);
        }
      };
      ImGui::PushFont(theme.heading_font ? theme.heading_font : theme.font, 26.0f * scale);
      center_text(config_.title.c_str());
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextUnformatted(config_.title.c_str());
      ImGui::PopTextWrapPos();
      ImGui::PopFont();
      if (!config_.body.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme.muted_text);
        center_text(config_.body.c_str());
        ImGui::TextWrapped("%s", config_.body.c_str());
        ImGui::PopStyleColor();
      }
      if (first_draw || action.show_keyboard) {
        ImGui::SetKeyboardFocusHere();
      }
      ImGui::SetNextItemWidth(-1.0f);
      const bool entered = ImGui::InputText("##body", buffer_.data(), buffer_.size(),
                                            ImGuiInputTextFlags_EnterReturnsTrue);
      if (pending_keyboard_request_ && theme.request_keyboard && !action.cancel) {
        keyboard_requested_ |= theme.request_keyboard();
      }
      // Defer the initial OS keyboard request until the input gains focus.
      pending_keyboard_request_ = first_draw || action.show_keyboard;
      bool confirmed = entered || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                       ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
      const bool mouse_released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
      const bool escaped = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
      const float button_width = portrait ?
          (ImGui::GetContentRegionAvail().x - 12.0f * scale) * 0.5f : 110.0f * scale;
      const float button_height = portrait ? std::max(44.0f, 44.0f * scale) : 32.0f * scale;
      const float buttons_width = button_width * 2.0f + 12.0f * scale;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                          (ImGui::GetContentRegionAvail().x - buttons_width) * 0.5f);
      confirmed |= ImGui::Button("Done", ImVec2(button_width, button_height)) && mouse_released;
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Button, theme.secondary);
      const bool cancelled = (ImGui::Button("Cancel", ImVec2(button_width, button_height)) &&
                              mouse_released) || action.cancel;
      ImGui::PopStyleColor();
      if (!theme.hide_shortcut_hints || !theme.hide_shortcut_hints()) {
        ImGui::PushFont(theme.font, 14.0f * scale);
        ImGui::PushStyleColor(ImGuiCol_Text, theme.muted_text);
        const char* hint = pad.connected ? "Enter: Search    B / Esc: Cancel" :
                                           "Enter: Search    Esc: Cancel";
        center_text(hint);
        ImGui::TextUnformatted(hint);
        ImGui::PopStyleColor();
        ImGui::PopFont();
      }
      if (confirmed || cancelled || escaped) {
        const bool canceled = cancelled || escaped;
        if (canceled) Complete({});
        else Choose(0, GetText());
        ImGui::CloseCurrentPopup();
        closing_ = true;
      }
      ImGui::EndPopup();
    } else {
      Complete({});
      closing_ = true;
    }
    ImGui::PopStyleColor(12);
    ImGui::PopStyleVar(7);
    ImGui::PopFont();
    return !closing_;
  }

}  // namespace rex::ui
