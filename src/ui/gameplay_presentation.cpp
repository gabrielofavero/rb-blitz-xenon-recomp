// SPDX-License-Identifier: GPL-2.0-only
#include "settings/runtime_values.h"
#include "settings/schema.h"
#include "platform/mobile_window_geometry.h"
#include "ui/gameplay_presentation.h"
#include "ui/portrait_viewport.h"
#include "settings/runtime_settings.h"
#include <rex/logging/log_category.h>
#include <rex/ui/ui_system.h>
#include <rex/gpu/graphics_presentation.h>
#include "hooks/render_settings.h"
#include "input/native_menu.h"
#include "platform/window_host.h"
#if defined(RB_BLITZ_IOS)
#include "platform/ios_display.h"
#elif defined(RB_BLITZ_ANDROID)
#include "platform/android_lifecycle.h"
#endif
#if defined(RB_BLITZ_XBOX_UWP)
#include <imgui.h>
#else
#include <SDL3/SDL.h>
#endif
#include <algorithm>
#include <array>
#include <optional>

namespace rb_blitz::ui {
namespace {
#if !defined(RB_BLITZ_XBOX_UWP)
bool preview_cutout_on_right = false;

SDL_Window* GetSDLWindow(rex::ui::IUISystem& context) {
  const auto native = context.GetNativeWindow();
  return native ? static_cast<SDL_Window*>(native->sdl) : nullptr;
}

bool ObserveWindow(SDL_Window* window, [[maybe_unused]] rex::ui::IUISystem* repair_queue = nullptr,
                   [[maybe_unused]] bool repair_frame = false) {
  using namespace platform;
  if (!settings::schema::CurrentReleaseUsesMobileWindowOrientation()) return false;
  if (!window || !SDL_IsMainThread()) return true;
  MobileWindowSample sample;
  sample.window = sample.surface = SDL_GetWindowID(window);
  SDL_GetWindowSize(window, &sample.logical_width, &sample.logical_height);
  SDL_GetWindowSizeInPixels(window, &sample.drawable_width, &sample.drawable_height);
  sample.active = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
#if defined(RB_BLITZ_IOS)
  const auto source = SDL_TextInputActive(window) ? IOSWindowSampleSource::kTextInput
      : repair_frame ? IOSWindowSampleSource::kRepair : IOSWindowSampleSource::kObserve;
  if (CompleteIOSWindowSample(sample, SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                              SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr), source)) {
    static SDL_WindowID pending_repair = 0;
    const auto id = SDL_GetWindowID(window);
    if (repair_frame) {
      REXLOG_INFO("mobile_geometry: restored the iOS Metal view to its window bounds");
    } else if (repair_queue && pending_repair != id) {
      pending_repair = id;
      // The current paint may already own a drawable. Recheck the live view
      // between frames before touching its geometry.
      repair_queue->PostTask([id] {
        if (pending_repair == id) pending_repair = 0;
        ObserveWindow(SDL_GetWindowFromID(id), nullptr, true);
      });
    }
  }
#elif defined(RB_BLITZ_ANDROID)
  CompleteAndroidWindowSample(sample);
#else
  const bool portrait = sample.logical_width < sample.logical_height;
  sample.orientation = portrait ? MobileOrientation::kPortrait
      : preview_cutout_on_right ? MobileOrientation::kLandscapeRight
                                : MobileOrientation::kLandscapeLeft;
  const int inset = std::min(44, std::min(sample.logical_width, sample.logical_height) / 8);
  sample.safe_x = !portrait && !preview_cutout_on_right ? inset : 0;
  sample.safe_y = portrait ? inset : 0;
  sample.safe_width = sample.logical_width - (portrait ? 0 : inset);
  sample.safe_height = sample.logical_height - (portrait ? inset + inset / 2 : 0);
#endif
  const auto before = CurrentMobileWindowGeometry();
  const auto after = g_mobile_window_geometry.Publish(sample);
  if (after.version != before.version)
    REXLOG_INFO("mobile_geometry: request version={} window={} surface={} orientation={} "
                "logical={}x{} drawable={}x{} safe={},{} {}x{}",
                after.version, after.window, after.surface, int(after.orientation),
                after.logical_width, after.logical_height, after.drawable_width, after.drawable_height,
                after.safe_x, after.safe_y, after.safe_width, after.safe_height);
  return true;
}
#endif

class GameplayPresentation final : public rex::ui::DialogBase {
 public:
  GameplayPresentation(rex::ui::IUISystem& context,
                       std::function<rex::gpu::IGraphicsPresentation*()> presentation,
                       std::function<void()> preview_notification)
      : context_(context), presentation_(std::move(presentation)),
        preview_notification_(std::move(preview_notification)) {}
 private:
  bool Draw(ImGuiIO& io) override {
#if defined(RB_BLITZ_XBOX_UWP)
    const PortraitViewport viewport{io.DisplaySize.x, io.DisplaySize.y, 0, 0,
                                    io.DisplaySize.x, io.DisplaySize.y};
#else
    (void)io;
    auto* window = GetSDLWindow(context_);
    const bool follows_window = ObserveWindow(window, &context_);
    int width = 0, height = 0;
    SDL_Rect safe{};
    if (window && !follows_window) {
      SDL_GetWindowSize(window, &width, &height);
      SDL_GetWindowSafeArea(window, &safe);
    }
    PortraitViewport viewport{float(width), float(height), float(safe.x), float(safe.y),
                              float(safe.w), float(safe.h)};
    if (!follows_window && window && settings::DesktopOrientationRouteReady())
      UpdateDesktopLayoutViewport(window, viewport);
#if defined(RB_BLITZ_IOS)
    void* native_window = window ? SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, nullptr) : nullptr;
    refresh_rate_.Update(native_window, settings::FrameRateLimit(settings::title::fps_limit.Get()));
#endif
#endif
#if !defined(RB_BLITZ_XBOX_UWP)
    if (follows_window) {
      if (auto* presentation = presentation_()) {
        const auto version = presentation->GetPresentationState().presented_geometry_version;
        if (platform::g_mobile_window_geometry.ConfirmPresentation(version))
          REXLOG_INFO("mobile_geometry: presented version={}", version);
      }
      // The guest publishes the viewport alongside its camera and target commit.
      // During preparation the previous image stays fitted to the new drawable.
    } else
#endif
    {
      const auto previous = CurrentPortraitViewport();
      if (viewport.width != previous.width || viewport.height != previous.height ||
          viewport.safe_x != previous.safe_x || viewport.safe_y != previous.safe_y ||
          viewport.safe_width != previous.safe_width || viewport.safe_height != previous.safe_height)
        REXLOG_INFO("portrait: viewport {}x{}, safe {},{} {}x{}", viewport.width, viewport.height,
                    viewport.safe_x, viewport.safe_y, viewport.safe_width, viewport.safe_height);
      PublishPortraitViewport(viewport);
    }
    const bool game = input::GameScreenActive();
#if defined(RB_BLITZ_XBOX_UWP)
    const bool portrait = false;
#else
    const bool portrait = game ? settings::GameplayPortraitEnabled() : settings::InterfacePortraitEnabled();
    if (!follows_window && (!orientation_ || *orientation_ != portrait)) {
      if (ApplyOrientation(portrait)) orientation_ = portrait;
    }
#endif
    const bool compact = settings::CompactPortraitRenderTargetActive();
#if defined(RB_BLITZ_XBOX_UWP)
    constexpr bool follows_window = false;
#endif
    const bool crop = !follows_window && portrait &&
                      (game ? !compact : input::PortraitInterfaceCropActive(compact, cropped_));
    const bool render_cutoff = crop && game && rb_blitz::settings::title::portrait_render_cutoff.Get();
    const auto source_width = settings::BootRenderWidth();
    const auto source_height = settings::BootRenderHeight();
    const auto visible_width = portrait ? (game
        ? settings::GameplayPortraitWidth() : settings::BootPortraitWidth()) : 0;
    // The presenter already receives the fitted image and its dimensions
    // together. Only the optional draw cutoff uses the guest's live size.
    if (crop == cropped_ && render_cutoff == render_cutoff_ &&
        (!render_cutoff || (source_width == source_width_ && source_height == source_height_ &&
                            visible_width == visible_width_))) return true;
    if (!presentation_()) return true;
    rb_blitz::settings::WriteRuntimeSetting("draw_visible_region", "false", rex::SettingLayer::kRuntime).accepted();
    if (render_cutoff) {
      const auto height = settings::BootRenderHeight();
      const auto width = settings::BootRenderWidth();
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_source_width",
                             std::to_string(width ? width : height * 16 / 9), rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_source_height", std::to_string(height), rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_width", std::to_string(visible_width), rex::SettingLayer::kRuntime).accepted();
      // Measured main-frame EDRAM pair. Dimensions and viewport/tile checks in
      // the backend exclude the shadow, bloom, downsample and helper passes.
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_color_info", "608", rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_depth_info", "66864", rex::SettingLayer::kRuntime).accepted(); // 0x10530
      rb_blitz::settings::WriteRuntimeSetting("draw_visible_region", "true", rex::SettingLayer::kRuntime).accepted();
    }
    if (crop && !cropped_) {
      safe_x_ = rb_blitz::settings::InspectRuntimeSetting("present_safe_area_x").active_value;
      safe_y_ = rb_blitz::settings::InspectRuntimeSetting("present_safe_area_y").active_value;
      cutoff_ = rb_blitz::settings::InspectRuntimeSetting("present_allow_overscan_cutoff").active_value;
      // Existing presenter overscan arithmetic scales both axes uniformly to
      // the surface height, with a centred horizontal crop. It never changes
      // the camera, guest projection, or rendered source proportions.
      rb_blitz::settings::WriteRuntimeSetting("present_safe_area_x", "1", rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("present_safe_area_y", "100", rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("present_allow_overscan_cutoff", "true", rex::SettingLayer::kRuntime).accepted();
    } else if (!crop && cropped_) {
      rb_blitz::settings::WriteRuntimeSetting("present_safe_area_x", safe_x_, rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("present_safe_area_y", safe_y_, rex::SettingLayer::kRuntime).accepted();
      rb_blitz::settings::WriteRuntimeSetting("present_allow_overscan_cutoff", cutoff_, rex::SettingLayer::kRuntime).accepted();
    }
    const bool entering_crop = crop && !cropped_;
    cropped_ = crop;
    render_cutoff_ = render_cutoff;
    source_width_ = source_width;
    source_height_ = source_height;
    visible_width_ = visible_width;
    if (entering_crop && preview_notification_) preview_notification_();
    REXLOG_INFO("portrait: {} {} source, preserving both axes", crop ? "cropping" : "fitting",
                compact ? "compact portrait" : "landscape");
    return true;
  }
#if !defined(RB_BLITZ_XBOX_UWP)
  void UpdateDesktopLayoutViewport(SDL_Window* window, PortraitViewport& viewport) {
    if (viewport.width <= 0 || viewport.height <= 0) return;
    SDL_GetWindowSizeInPixels(window, &viewport.drawable_width, &viewport.drawable_height);
    const std::array orientation{settings::InterfacePortraitEnabled(),
                                 settings::GameplayPortraitEnabled(), input::GameScreenActive()};
    const bool portrait = orientation[orientation[2] ? 1 : 0];
    const auto crop_height = settings::BootPortraitHeight();
    const auto crop_width = settings::BootPortraitWidth();
    if (portrait && crop_height && crop_width && viewport.width > viewport.height) {
      // Fullscreen keeps the native window size. Lay out the guest inside its centered crop.
      const float aspect = float(crop_width) / crop_height;
      const float width = std::min(viewport.width, viewport.height * aspect);
      const float left = (viewport.width - width) / 2;
      const float safe_left = std::clamp(viewport.safe_x - left, 0.f, width);
      const float safe_right = std::clamp(viewport.safe_x + viewport.safe_width - left, safe_left, width);
      viewport.safe_x = safe_left;
      viewport.safe_width = safe_right - safe_left;
      viewport.width = width;
      viewport.drawable_width = std::min(viewport.drawable_width, int(viewport.drawable_height * aspect));
    }
    const auto previous = CurrentPortraitViewport();
    if (layout_orientation_ != orientation || viewport.width != previous.width ||
        viewport.height != previous.height || viewport.drawable_width != previous.drawable_width ||
        viewport.drawable_height != previous.drawable_height || viewport.safe_x != previous.safe_x ||
        viewport.safe_y != previous.safe_y || viewport.safe_width != previous.safe_width ||
        viewport.safe_height != previous.safe_height) {
      layout_orientation_ = orientation;
      ++layout_revision_;
    }
    viewport.geometry_version = layout_revision_;
  }

  bool ApplyOrientation(bool portrait) {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
    (void)portrait;
    return false;
#else
    if (platform::window_host::Active()) return platform::window_host::SetOrientation(portrait);
    const auto native = context_.GetNativeWindow();
    if (!native || !native->sdl) return false;
    auto* window = static_cast<SDL_Window*>(native->sdl);
    if (SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))
      return true;
    int width = 0, height = 0;
    if (!SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0) return false;
    if ((width < height) == portrait) return true;
    window_sizes_[width < height] = {width, height};
    auto target = window_sizes_[portrait];
    if (!target.x) target = {height, width};
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable)) {
      int top = 0, left = 0, bottom = 0, right = 0;
      SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);
      const double fit = std::min({1., double(std::max(1, usable.w - left - right)) / target.x,
                                      double(std::max(1, usable.h - top - bottom)) / target.y});
      target = {std::max(1, int(target.x * fit)), std::max(1, int(target.y * fit))};
    }
    return SDL_SetWindowSize(window, target.x, target.y);
#endif
  }
#endif
  rex::ui::IUISystem& context_;
#if defined(RB_BLITZ_IOS)
  platform::IOSRefreshRateHint refresh_rate_;
#endif
#if !defined(RB_BLITZ_XBOX_UWP)
  std::optional<bool> orientation_;
  std::array<SDL_Point, 2> window_sizes_{};
  std::optional<std::array<bool, 3>> layout_orientation_;
  uint64_t layout_revision_ = 0;
#endif
  std::function<rex::gpu::IGraphicsPresentation*()> presentation_;
  std::function<void()> preview_notification_;
  bool cropped_ = false, render_cutoff_ = false;
  uint32_t source_width_ = 0, source_height_ = 0, visible_width_ = 0;
  std::string safe_x_, safe_y_, cutoff_;
};
}
void ObserveMobileWindowGeometry(rex::ui::IUISystem& context) {
#if !defined(RB_BLITZ_XBOX_UWP)
  ObserveWindow(GetSDLWindow(context), &context);
#else
  (void)context;
#endif
}

bool HandleMobileRotationPreview(rex::ui::IUISystem& context, rex::InputEvent& event) {
#if defined(__APPLE__) && !defined(RB_BLITZ_IOS)
  if (!settings::title::mobile_rotation_preview.Get() || !settings::title::mobile_preview.Get())
    return false;
  using Key = rex::VirtualKey;
  using Type = rex::InputEvent::Type;
  if ((event.type != Type::kKeyDown && event.type != Type::kKeyUp) ||
      event.key < Key::kF6 || event.key > Key::kF10) return false;
  event.handled = true;
  if (event.type != Type::kKeyDown || event.repeat) return true;
  auto* window = GetSDLWindow(context);
  if (!window) return true;
  if (event.key == Key::kF6) {
    preview_cutout_on_right = !preview_cutout_on_right;
    ObserveWindow(window);
    return true;
  }
  const bool portrait = event.key == Key::kF7 || event.key == Key::kF9;
  const bool tablet = event.key == Key::kF9 || event.key == Key::kF10;
  preview_cutout_on_right = event.key == Key::kF10;
  int width = tablet ? 3 : 201;
  int height = tablet ? 4 : 437;
  if (!portrait) std::swap(width, height);
  const int preferred = tablet ? 200 : 2;
  int multiple = preferred;
  SDL_Rect usable{};
  if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable))
    multiple = std::max(1, std::min({preferred, (usable.w - 40) / width, (usable.h - 60) / height}));
  if (!SDL_SetWindowSize(window, width * multiple, height * multiple))
    REXLOG_WARN("mobile_geometry: preview resize failed: {}", SDL_GetError());
  ObserveWindow(window);
  return true;
#else
  (void)context;
  (void)event;
  return false;
#endif
}

std::unique_ptr<rex::ui::IDialog> CreateGameplayPresentation(
    rex::ui::IUISystem& context,
    std::function<rex::gpu::IGraphicsPresentation*()> presentation,
    std::function<void()> preview_notification) {
  return std::make_unique<GameplayPresentation>(context, std::move(presentation),
                                               std::move(preview_notification));
}
}
