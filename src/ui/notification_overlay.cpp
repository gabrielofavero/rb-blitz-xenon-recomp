// SPDX-License-Identifier: GPL-2.0-only
#include "ui/notification_overlay.h"
#include "ui/notifications.h"
#include "ui/help_layout.h"
#include "ui/download_prompt.h"

#include <atomic>
#include <deque>
#include <numbers>

#include "assets/texture_override.h"
#include "hooks/render_settings.h"
#include "input/input_icons.h"
#include "input/last_device.h"
#include "input/native_menu.h"
#include "localization/format.h"
#include "settings/portrait_render_target.h"
#include "settings/runtime_settings.h"
#include "store/store_download_service.h"

#include <imgui.h>
#include <rex/ui/ui_system.h>
#include <rex/ui/style.h>

namespace rb_blitz::ui::download_prompt {
namespace {
std::atomic<bool> foreground{true};
std::atomic<bool> safe{false};
std::atomic<bool> transfer_safe{false};
}

void Observe(uint32_t screen, View view, bool hold_available) {
  const bool active = foreground.load();
  const bool may_transfer = active && view != View::kUnsafe;
  const bool show = active && view == View::kSafe;
  safe.store(show);
  if (transfer_safe.exchange(may_transfer) != may_transfer) store::SetDownloadMenuSafe(may_transfer);
  RefreshHold().Context(screen, show && hold_available && store::DownloadRefreshAvailable());
}

void SetForeground(bool active) {
  foreground.store(active);
  if (!active) Observe(0, View::kUnsafe, false);
}
}  // namespace rb_blitz::ui::download_prompt

namespace rb_blitz::ui::notifications {
namespace {
Notice DownloadNotice(const store::DownloadEvent& event, uint64_t sequence) {
  using Kind = store::DownloadEventKind;
  using localization::Format;
  using localization::Text;
  Notice notice{"store.download." + std::to_string(sequence), Level::kInfo, {}, {}, true,
                event.queue_drained};
  switch (event.kind) {
    case Kind::kAdded:
      notice.title = Text("recomp.store.download.queued_title");
      notice.description = Format("recomp.store.download.queued_body", event.title);
      notice.refresh_action = false;
      break;
    case Kind::kInstalled:
      notice.title = Text("recomp.store.download.complete_title");
      notice.description = Format("recomp.store.download.complete_body", event.title);
      break;
    case Kind::kDrained:
      notice.title = Text("recomp.store.download.ready_title");
      notice.description = Text("recomp.store.download.ready_body");
      break;
    case Kind::kFailed:
    case Kind::kRejected:
      notice.level = Level::kWarning;
      notice.title = Text("recomp.store.download.failed_title");
      if (event.kind == Kind::kRejected && event.error == store::DownloadError::kBusy)
        notice.description = Text("recomp.store.download.queue_full");
      else if (event.kind == Kind::kRejected && !event.detail.empty())
        notice.description = event.detail;
      else
        notice.description = Format("recomp.store.download.failed_body", event.title);
      notice.refresh_action = false;
      break;
  }
  return notice;
}

std::string RefreshHint() {
  namespace icons = input::icons;
  const auto device = input::last_device::Current();
  if (device.using_touch || device.family == input::last_device::Family::kMouse)
    return std::string(localization::Text("recomp.store.download.refresh_hold_pointer"));
  const auto icon = icons::Hint(icons::CaptureActive(assets::ControllerSchemeRegistry()),
                               {profile::InputRowKind::kGeneralBinding, "start"});
  return localization::Format("recomp.store.download.refresh_hold", icon.legend);
}

class NotificationDialog final : public rex::ui::DialogBase {
 public:
  explicit NotificationDialog(rex::ui::IUISystem& ui) : ui_(ui) {}

  bool Draw(ImGuiIO& io) override {
    auto& hold = download_prompt::RefreshHold();
    const bool in_menu = download_prompt::safe.load();
    if (in_menu) {
      for (const auto& event : store::TakeDownloadEvents())
        deferred_downloads_.push_back(DownloadNotice(event, ++download_sequence_));
      while (!deferred_downloads_.empty() && SharedQueue().TryPost(deferred_downloads_.front()))
        deferred_downloads_.pop_front();
    }
    const auto progress = hold.Progress();
    const auto frame = SharedQueue().Tick(Queue::Clock::now(), in_menu, progress.has_value());
    if (!frame || io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) {
      hold.Visible({});
      return true;
    }
    const bool action = frame->notice.refresh_action && hold.Ready() && frame->visibility > .8f;
    const auto& theme = ui_.GetStyle().toast;
    const float scale = std::clamp(io.DisplaySize.y / 720.0f, 0.65f, 1.5f);
    const float margin = 16.0f * scale;
    const float width = std::min(380.0f * scale, io.DisplaySize.x - margin * 2);
    if (width < 60.0f) { hold.Visible({}); return true; }
    const float pad = 17.0f * scale;
    const float text_width = width - pad * 2;
    const float title_size = 21.0f * scale;
    const float body_size = 16.0f * scale;
    ImGui::PushFont(theme.heading_font, title_size);
    ImFont* heading = ImGui::GetFont();
    const std::string title = help::FitCaption(frame->notice.title, [&](const std::string& text) {
      const auto bounds = heading->CalcTextSizeA(title_size, 1e9f, text_width, text.c_str());
      return bounds.x <= text_width && bounds.y <= title_size * 2.1f;
    });
    const float title_height = heading->CalcTextSizeA(title_size, 1e9f, text_width,
                                                     title.c_str()).y;
    ImGui::PopFont();
    ImGui::PushFont(theme.font, body_size);
    ImFont* body = ImGui::GetFont();
    const std::string description = help::FitCaption(frame->notice.description, [&](const std::string& text) {
      const auto bounds = body->CalcTextSizeA(body_size, 1e9f, text_width, text.c_str());
      return bounds.x <= text_width && bounds.y <= body_size * 4.1f;
    });
    const float body_height = body->CalcTextSizeA(body_size, 1e9f, text_width,
                                                 description.c_str()).y;
    ImGui::PopFont();
    const float action_height = action ? std::max(44.f, 44.f * scale) : 0.f;
    const float height = pad * 2 + title_height + 5.0f * scale + body_height + action_height;
    const float alpha = frame->visibility;
    using settings::ReadSdkSetting;
    const auto source = settings::PresentationPointerSource(
        {int32_t(settings::BootRenderWidth()), int32_t(settings::BootRenderHeight())},
        {ReadSdkSetting<int32_t>("ui.video_mode_width"), ReadSdkSetting<int32_t>("ui.video_mode_height")},
        ReadSdkSetting<bool>("gpu.xenos.present_source_aspect"));
    const auto rect = input::MenuPresentedRect(int(io.DisplaySize.x), int(io.DisplaySize.y),
        source.width, source.height, ReadSdkSetting<bool>("gpu.xenos.present_letterbox"),
        ReadSdkSetting<bool>("gpu.xenos.present_allow_overscan_cutoff"),
        ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_x"),
        ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_y"));
    const float top = BannerTop(io.DisplaySize.x, io.DisplaySize.y, float(rect.height), height,
                               8 * scale, CurrentPortraitViewport());
    // Slide from beyond the right edge, with a smooth pop/fade at both ends.
    const ImVec2 pos(io.DisplaySize.x - margin - width + (1 - alpha) * (width + margin), top);
    if (action) {
      hold.Visible(download_prompt::Bounds{pos.x / io.DisplaySize.x,
          (pos.y + height - action_height) / io.DisplaySize.y,
          (pos.x + width) / io.DisplaySize.x, (pos.y + height) / io.DisplaySize.y});
    } else {
      hold.Visible({});
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ui_.GetStyle().metrics.toast_rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar;
    if (ImGui::Begin("##rb_blitz_notification", nullptr, flags)) {
      auto* draw = ImGui::GetWindowDrawList();
      draw->PushClipRect(pos, ImVec2(pos.x + width, pos.y + height));
      const auto color = [alpha](ImVec4 c) {
        c.w *= alpha;
        return ImGui::GetColorU32(c);
      };
      draw->AddText(heading, title_size, ImVec2(pos.x + pad, pos.y + pad),
                    color(rex::ui::ToImVec4(theme.title)), title.c_str(), nullptr, text_width);
      draw->AddText(body, body_size, ImVec2(pos.x + pad, pos.y + pad + title_height + 5 * scale),
                    color(theme.muted_text), description.c_str(), nullptr, text_width);
      if (action) {
        const float center_y = pos.y + height - action_height / 2;
        const ImVec2 ring(pos.x + pad + 9 * scale, center_y);
        draw->AddCircle(ring, 9 * scale, color(theme.muted_text), 24, 1.5f * scale);
        if (progress && *progress > 0.f) {
          constexpr float pi = std::numbers::pi_v<float>;
          draw->PathArcTo(ring, 9 * scale, -pi / 2, -pi / 2 + *progress * 2 * pi, 30);
          draw->PathStroke(color(rex::ui::ToImVec4(theme.title)), 0, 2.5f * scale);
        }
        const std::string hint = RefreshHint();
        draw->AddText(body, body_size, ImVec2(ring.x + 17 * scale, center_y - body_size / 2),
                      color(rex::ui::ToImVec4(theme.title)), hint.c_str(), nullptr,
                      std::max(1.f, text_width - 26 * scale));
      }
      // A small severity marker distinguishes info, warning and error notices.
      const ImVec4 marker = frame->notice.level == Level::kError ? ImVec4(1, .22f, .18f, 1) :
          frame->notice.level == Level::kWarning ? ImVec4(1, .75f, .2f, 1) :
                                                   ImVec4(.5f, .8f, 1, 1);
      draw->AddCircleFilled(ImVec2(pos.x + width - 11 * scale, pos.y + 11 * scale),
                            2.5f * scale, color(marker));
      draw->PopClipRect();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    return true;
}
 private:
  rex::ui::IUISystem& ui_;
  uint64_t download_sequence_ = 0;
  std::deque<Notice> deferred_downloads_;
};
}  // namespace

std::unique_ptr<rex::ui::IDialog> CreateOverlay(rex::ui::IUISystem& ui) {
  return std::make_unique<NotificationDialog>(ui);
}
}  // namespace rb_blitz::ui::notifications
