#include "gpu/xenos/host/xenos_presentation.h"

#include <utility>

#include <imgui.h>

#if REX_PLATFORM_ANDROID
#include <android/native_window.h>
#include <SDL3/SDL_video.h>
#endif

#include "gpu/xenos/host/immediate_drawer.h"

namespace rex::gpu {

XenosPresentation::XenosPresentation(const NativeWindow& window) : surface_(window) {}

std::unique_ptr<XenosPresentation> XenosPresentation::Create(
    const NativeWindow& window, GraphicsProvider& provider, const XenosGraphicsDriverBase& driver,
    Presenter::HostGPULossCallback loss_callback) {
  std::unique_ptr<XenosPresentation> presentation(new XenosPresentation(window));
  presentation->presenter_ = provider.CreatePresenter(driver, std::move(loss_callback));
  if (!presentation->presenter_) {
    return nullptr;
  }
  presentation->drawer_ = provider.CreateImmediateDrawer();
  if (!presentation->drawer_) {
    return nullptr;
  }
  presentation->drawer_->SetPresenter(presentation->presenter_.get());
  presentation->overlay_ = std::make_unique<ImGuiOverlay>(*presentation->drawer_);
  presentation->presenter_->AddOverlayLayer(presentation.get(), 0);
  return presentation;
}

XenosPresentation::~XenosPresentation() {
  if (presenter_) {
    presenter_->RemoveOverlayLayer(this);
    presenter_->Attach(nullptr, nullptr);
  }
  overlay_.reset();
  if (drawer_) {
    drawer_->SetPresenter(nullptr);
  }
  drawer_.reset();
  presenter_.reset();
#if REX_PLATFORM_ANDROID
  if (auto* window = static_cast<ANativeWindow*>(surface_.GetWindow().window)) {
    ANativeWindow_release(window);
  }
#endif
}

void XenosPresentation::Resize(u32 width, u32 height) {
#if REX_PLATFORM_MAC
  u32 current_width = 0, current_height = 0;
  if (surface_.GetSize(current_width, current_height) &&
      current_width == width && current_height == height) return;
#endif
  surface_.SetSize(width, height);
  if (attached_) {
    presenter_->OnSurfaceResize();
  }
}

bool XenosPresentation::ConnectToWindow() {
#if REX_PLATFORM_ANDROID
  if (surface_.GetWindow().type == NativeWindow::Type::kAndroid) {
    auto* previous = static_cast<ANativeWindow*>(surface_.GetWindow().window);
    auto* sdl_window = static_cast<SDL_Window*>(surface_.GetWindow().sdl);
    const auto properties = SDL_GetWindowProperties(sdl_window);
    if (!SDL_LockProperties(properties)) {
      return false;
    }
    auto* window = static_cast<ANativeWindow*>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr));
    if (window && window != previous) {
      ANativeWindow_acquire(window);
    }
    SDL_UnlockProperties(properties);
    if (window != previous) {
      if (attached_) {
        presenter_->Attach(nullptr, nullptr);
        attached_ = false;
      }
      surface_.SetAndroidWindow(window);
      if (previous) {
        ANativeWindow_release(previous);
      }
    }
    if (!window) {
      return false;
    }
  }
#endif
  u32 width = 0;
  u32 height = 0;
  if (!surface_.GetSize(width, height)) {
    return false;
  }
  if (!attached_) {
    attached_ = presenter_->Attach(this, &surface_);
  }
  return attached_;
}

void XenosPresentation::SetOverlays(ImDrawData& draw_data) {
  overlay_->UpdateTextures(draw_data);
  draw_data_ = &draw_data;
}

void XenosPresentation::Present() {
  presenter_->Paint(true);
  draw_data_ = nullptr;
}

void XenosPresentation::Draw(OverlayDrawContext& context) {
  if (draw_data_ != nullptr) {
    overlay_->Render(context, *draw_data_);
  }
}

}  // namespace rex::gpu
