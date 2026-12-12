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
#include "input/title_input.h"
#include "localization/format.h"
#include "settings/portrait_render_target.h"
#include "settings/runtime_settings.h"
#include "store/store_download_service.h"
#include "ui/achievements_overlay.h"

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
CloseButton close_button;

bool CloseInputAvailable() {
  return input::HostInputFocused() && !input::SystemUIActive() && !achievements::Active();
}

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
  ~NotificationDialog() override { close_button.Present({}); }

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
      close_button.Present({});
      return true;
    }
    const bool portrait = io.DisplaySize.x < io.DisplaySize.y;
    const bool action = frame->notice.refresh_action && hold.Ready() &&
                        (portrait || frame->visibility > .8f);
    const auto& theme = ui_.GetStyle().toast;
    const float scale = portrait ? 1.f : std::clamp(io.DisplaySize.y / 720.0f, 0.65f, 1.5f);
    const auto viewport = CurrentPortraitViewport();
    using settings::ReadSdkSetting;
    auto source = settings::PresentationPointerSource(
        {int32_t(settings::BootRenderWidth()), int32_t(settings::BootRenderHeight())},
        {ReadSdkSetting<int32_t>("ui.video_mode_width"), ReadSdkSetting<int32_t>("ui.video_mode_height")},
        ReadSdkSetting<bool>("gpu.xenos.present_source_aspect"));
    if (portrait && viewport.geometry_version && viewport.width < viewport.height)
      source = {viewport.drawable_width, viewport.drawable_height};
    const auto rect = input::MenuPresentedRect(int(io.DisplaySize.x), int(io.DisplaySize.y),
        source.width, source.height, ReadSdkSetting<bool>("gpu.xenos.present_letterbox"),
        ReadSdkSetting<bool>("gpu.xenos.present_allow_overscan_cutoff"),
        ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_x"),
        ReadSdkSetting<int32_t>("gpu.xenos.present_safe_area_y"));
    const auto area = portrait ? SnackbarArea(io.DisplaySize.x, io.DisplaySize.y,
        rect.height > 0 ? float(rect.height) : io.DisplaySize.y, viewport)
        : download_prompt::Bounds{};
    const float margin = 16.0f * scale;
    const float width = portrait ? area.right - area.left
                                 : std::min(380.0f * scale, io.DisplaySize.x - margin * 2);
    constexpr float close_size = 44.f;
    constexpr float close_inset = 4.f;
    const float pad = portrait ? 12.f : 17.0f * scale;
    const float text_width = portrait ? width - pad - close_size - close_inset
                                      : width - pad * 2;
    if (width < 60.0f || text_width <= 0) {
      hold.Visible({});
      close_button.Present({});
      return true;
    }
    const float title_size = portrait ? 16.f : 21.0f * scale;
    const float body_size = portrait ? 15.f : 16.0f * scale;
    const float text_gap = portrait ? 3.f : 5.f * scale;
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
    const std::string hint = action ? RefreshHint() : std::string{};
    const float hint_width = std::max(1.f, width - pad * 2 - 26 * scale);
    const float hint_height = portrait && action
        ? body->CalcTextSizeA(body_size, 1e9f, hint_width, hint.c_str()).y : body_size;
    ImGui::PopFont();
    const float action_height = action ? std::max({44.f, 44.f * scale, hint_height + 12}) : 0.f;
    const float message_height = pad * 2 + title_height + text_gap + body_height;
    const float height = (portrait ? std::max(message_height, close_size + 2 * close_inset)
                                   : message_height) + action_height;
    if (portrait && height > area.bottom - area.top) {
      hold.Visible({});
      close_button.Present({});
      return true;
    }
    const float alpha = frame->visibility;
    const ImVec2 pos = portrait
        ? ImVec2(area.left, area.bottom - height + (1 - alpha) * 8)
        : ImVec2(io.DisplaySize.x - margin - width + (1 - alpha) * (width + margin),
                 BannerTop(io.DisplaySize.x, io.DisplaySize.y, float(rect.height), height,
                           8 * scale, viewport));
    const ImVec2 close_center(pos.x + width - close_inset - close_size / 2,
                              pos.y + close_inset + close_size / 2);
    const auto normalize = [&](float left, float top, float right, float bottom) {
      return download_prompt::Bounds{left / io.DisplaySize.x, top / io.DisplaySize.y,
                                     right / io.DisplaySize.x, bottom / io.DisplaySize.y};
    };
    const bool close_ready = portrait && alpha > .8f && !frame->dismissing &&
                             CloseInputAvailable() && input::MobilePointerGeometryVersion().has_value();
    const float half_close = close_size / 2;
    const bool close_pressed = close_button.Present(close_ready
        ? std::optional(CloseButton::Target{frame->id, normalize(
            close_center.x - half_close, close_center.y - half_close,
            close_center.x + half_close, close_center.y + half_close)})
        : std::nullopt);
    if (action && (!portrait || (alpha > .8f && !frame->dismissing))) {
      hold.Visible(normalize(pos.x, pos.y + height - action_height, pos.x + width, pos.y + height));
    } else {
      hold.Visible({});
    }
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,
                          portrait ? ImVec4(.12f, .11f, .14f, 1) : ImVec4(0, 0, 0, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,
                        portrait ? 10.f : ui_.GetStyle().metrics.toast_rounding);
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
      const auto heading_color = portrait ? ImVec4(.98f, .97f, 1, 1) : rex::ui::ToImVec4(theme.title);
      const auto body_color = portrait ? ImVec4(.88f, .86f, .91f, 1) : theme.muted_text;
      draw->AddText(heading, title_size, ImVec2(pos.x + pad, pos.y + pad),
                    color(heading_color), title.c_str(), nullptr, text_width);
      draw->AddText(body, body_size, ImVec2(pos.x + pad, pos.y + pad + title_height + text_gap),
                    color(body_color), description.c_str(), nullptr, text_width);
      if (action) {
        const float center_y = pos.y + height - action_height / 2;
        const ImVec2 ring(pos.x + pad + 9 * scale, center_y);
        const auto accent = portrait ? ImVec4(.85f, .76f, 1, 1) : rex::ui::ToImVec4(theme.title);
        if (portrait)
          draw->AddLine({pos.x + pad, center_y - action_height / 2},
                        {pos.x + width - pad, center_y - action_height / 2},
                        color({1, 1, 1, .15f}));
        draw->AddCircle(ring, 9 * scale, color(body_color), 24, 1.5f * scale);
        if (progress && *progress > 0.f) {
          constexpr float pi = std::numbers::pi_v<float>;
          draw->PathArcTo(ring, 9 * scale, -pi / 2, -pi / 2 + *progress * 2 * pi, 30);
          draw->PathStroke(color(accent), 0, 2.5f * scale);
        }
        draw->AddText(body, body_size, ImVec2(ring.x + 17 * scale, center_y - hint_height / 2),
                      color(accent), hint.c_str(), nullptr, hint_width);
      }
      // A small severity marker distinguishes info, warning and error notices.
      const ImVec4 marker = frame->notice.level == Level::kError ? ImVec4(1, .22f, .18f, 1) :
          frame->notice.level == Level::kWarning ? ImVec4(1, .75f, .2f, 1) :
                                                   ImVec4(.5f, .8f, 1, 1);
      if (portrait) {
        if (frame->notice.level != Level::kInfo)
          draw->AddRectFilled({pos.x + 4, pos.y + pad}, {pos.x + 7, pos.y + height - action_height - pad},
                              color(marker), 1.5f);
        if (close_pressed)
          draw->AddCircleFilled(close_center, 16.f, color({1, 1, 1, .17f}));
        const auto ink = color(heading_color);
        constexpr float arm = 6.f;
        draw->AddLine({close_center.x - arm, close_center.y - arm},
                      {close_center.x + arm, close_center.y + arm}, ink, 2.f);
        draw->AddLine({close_center.x - arm, close_center.y + arm},
                      {close_center.x + arm, close_center.y - arm}, ink, 2.f);
      } else {
        draw->AddCircleFilled(ImVec2(pos.x + width - 11 * scale, pos.y + 11 * scale),
                              2.5f * scale, color(marker));
      }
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

bool RouteClosePointer(PointerSource source, download_prompt::PointerPhase phase, float x, float y) {
  using download_prompt::PointerPhase;
  if (phase != PointerPhase::kCancel && !CloseInputAvailable()) {
    if (phase == PointerPhase::kDown) return false;
    x = y = -1;
  }
  return close_button.Pointer(SharedQueue(), source, phase, x, y);
}

std::unique_ptr<rex::ui::IDialog> CreateOverlay(rex::ui::IUISystem& ui) {
  return std::make_unique<NotificationDialog>(ui);
}
}  // namespace rb_blitz::ui::notifications
