#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.System.UserProfile.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.ViewManagement.h>

#include <algorithm>
#include <array>
#include <cmath>

#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_driver.h>
#include <rex/utility.h>

namespace rex::ui::uwp {

namespace {

using namespace winrt::Windows::UI::Core;
using winrt::Windows::Graphics::Display::DisplayInformation;
using winrt::Windows::UI::ViewManagement::InputPane;

class CoreWindowDriver final : public IUIDriver {
 public:
  std::string_view GetName() const override { return "uwp"; }

  Result<void> Initialize(IDriverContext&) override {
    if (!wake_) {
      wake_.attach(CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE));
      if (!wake_) {
        return Err(ErrorCategory::kPlatform, "create CoreWindow wake event", GetLastError());
      }
    }
    return Ok();
  }

  void Shutdown() override { CloseUIWindow(); }
  bool HasDisplay() const override { return CoreWindow::GetForCurrentThread() != nullptr; }

  Result<void> OpenWindow(const WindowConfig& config) override {
    window_ = CoreWindow::GetForCurrentThread();
    if (!window_) {
      return Err(ErrorCategory::kPlatform, "CoreWindow activation is required");
    }
    try {
      display_ = DisplayInformation::GetForCurrentView();
      if (config.height > 1080) {
        // Xbox keeps its CoreWindow in 1080p coordinates even on a UHD output.
        // Use the title's backing size for the CoreWindow swap chain.
        backing_size_ = {config.width, config.height};
      }
      visible_ = window_.Visible();
      closed_ = false;
      opened_ = true;
      resize_ = window_.SizeChanged(winrt::auto_revoke,
          [this](auto&&, auto&&) { EmitSetup(UIEvent::Type::kResize); });
      visibility_ = window_.VisibilityChanged(winrt::auto_revoke, [this](auto&&, auto const& args) {
        visible_ = args.Visible();
        if (listener_) listener_->OnUIEvent(UIEvent(UIEvent::Type::kVisibility));
      });
      activation_ = window_.Activated(winrt::auto_revoke, [this](auto&&, auto const& args) {
        focused_ = args.WindowActivationState() != CoreWindowActivationState::Deactivated;
        REXUI_INFO("Xbox CoreWindow focus={}", focused_);
        EmitSetup(UIEvent::Type::kFocus);
      });
      close_ = window_.Closed(winrt::auto_revoke, [this](auto&&, auto&&) {
        closed_ = true;
        if (listener_) listener_->OnUIEvent(UIEvent(UIEvent::Type::kClose));
      });
      key_down_ = window_.KeyDown(winrt::auto_revoke, [this](auto&&, auto const& args) {
        DispatchKey(args, InputEvent::Type::kKeyDown);
      });
      key_up_ = window_.KeyUp(winrt::auto_revoke, [this](auto&&, auto const& args) {
        DispatchKey(args, InputEvent::Type::kKeyUp);
      });
      character_ = window_.CharacterReceived(winrt::auto_revoke, [this](auto&&, auto const& args) {
        if (!listener_) return;
        InputEvent event{.type = InputEvent::Type::kKeyChar, .character = args.KeyCode()};
        listener_->OnInputEvent(event);
        args.Handled(event.handled);
      });
      navigation_ = SystemNavigationManager::GetForCurrentView();
      back_ = navigation_.BackRequested(winrt::auto_revoke,
          [](auto&&, auto const& args) { args.Handled(true); });
      window_.Activate();
      return Ok();
    } catch (const winrt::hresult_error& error) {
      CloseUIWindow();
      return Err(ErrorCategory::kPlatform, winrt::to_string(error.message()), error.code());
    }
  }

  void CloseUIWindow() override {
    back_.revoke();
    character_.revoke();
    key_up_.revoke();
    key_down_.revoke();
    close_.revoke();
    activation_.revoke();
    visibility_.revoke();
    resize_.revoke();
    navigation_ = nullptr;
    display_ = nullptr;
    window_ = nullptr;
    backing_size_ = {};
    focused_ = false;
    visible_ = false;
    opened_ = false;
  }

  // Xbox owns the fullscreen surface and display mode.
  void SetTitle(std::string_view) override {}
  void SetSize(u32, u32) override {}
  void SetLimits(u32, u32, AspectRatio) override {}
  void SetFullscreen(bool, bool, i32, u32, u32) override {}
  void RaiseWindow() override { if (window_) window_.Activate(); }
  void SetCursorShape(bool, CursorShape) override {}
  void SetPointerMode(PointerMode) override {}
  void CaptureMouse(bool) override {}

  f32 GetContentScale() const override {
    if (backing_size_.height_px && window_) {
      const f32 window_height = window_.Bounds().Height;
      if (window_height > 0.0f) return backing_size_.height_px / window_height;
    }
    return display_ ? static_cast<f32>(display_.RawPixelsPerViewPixel()) : 1.0f;
  }
  WindowSize GetWindowSize() const override {
    if (!window_) return {};
    if (backing_size_.height_px) return backing_size_;
    const auto bounds = window_.Bounds();
    const f32 scale = GetContentScale();
    return {static_cast<u32>(std::lround(bounds.Width * scale)),
            static_cast<u32>(std::lround(bounds.Height * scale))};
  }
  bool HasFocus() const override { return focused_; }
  bool IsDrawableAvailable() const override { return visible_ && !closed_; }

  void SetTextInputActive(bool active) override {
    if (!window_) return;
    try {
      const auto pane = InputPane::GetForCurrentView();
      if (active) pane.TryShow();
      else pane.TryHide();
    } catch (const winrt::hresult_error&) {
      // The system keyboard is optional for this view.
    }
  }

  Result<NativeWindow> GetNativeWindow() const override {
    if (!window_) return Err<NativeWindow>(ErrorCategory::kNotFound, "no active CoreWindow");
    return NativeWindow{.type = NativeWindow::Type::kCoreWindow,
                        .window = winrt::get_unknown(window_)};
  }

  bool WaitEvents(IUIEventListener& listener, u32 timeout_ms) override {
    if (!window_) return false;
    const auto dispatcher = window_.Dispatcher();
    listener_ = &listener;
    ScopeGuard unbind([this] { listener_ = nullptr; });
    if (opened_) {
      opened_ = false;
      focused_ = window_.Visible();
      listener.OnUIEvent(UISetupEvent(UIEvent::Type::kOpened, true));
    }
    const auto start = GetTickCount64();
    for (;;) {
      dispatcher.ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
      if (closed_) return false;
      const auto elapsed = GetTickCount64() - start;
      if (elapsed >= timeout_ms) return true;
      // CoreDispatcher and SDK work use independent queues. Bound dispatch latency.
      const auto wait = static_cast<DWORD>(std::min<u64>(8, timeout_ms - elapsed));
      if (WaitForSingleObjectEx(wake_.get(), wait, FALSE) != WAIT_TIMEOUT) return true;
    }
  }

  void WakeUp() override { SetEvent(wake_.get()); }
  Result<u32> ShowMessageBox(MessageType, std::string_view, std::string_view,
                            std::span<const std::string>) override {
    return Err<u32>(ErrorCategory::kNotImplemented, "native console message box");
  }
  Result<std::vector<std::filesystem::path>> ShowFileDialog(const FileDialogConfig&) override {
    return Err<std::vector<std::filesystem::path>>(ErrorCategory::kNotImplemented,
                                                   "native console file picker");
  }
  std::vector<Monitor> GetDisplays() override {
    const auto size = GetWindowSize();
    if (!size.width_px || !size.height_px) return {};
    return {{.name = "Xbox display", .width = size.width_px, .height = size.height_px,
             .content_scale = GetContentScale()}};
  }
  std::vector<HostLocale> GetPreferredLocales() override {
    std::vector<HostLocale> locales;
    for (const auto& language : winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages()) {
      std::string tag = winrt::to_string(language);
      tag.resize(tag.find('-') == std::string::npos ? tag.size() : tag.find('-'));
      locales.push_back({.language = std::move(tag), .country = {}});
    }
    return locales;
  }
  std::string GetClipboardText() override { return {}; }
  void SetClipboardText(std::string_view) override {}

 private:
  void EmitSetup(UIEvent::Type type) {
    if (listener_) listener_->OnUIEvent(UISetupEvent(type));
  }

  void DispatchKey(const KeyEventArgs& args, InputEvent::Type type) {
    if (!listener_) return;
    const auto key = static_cast<u16>(args.VirtualKey());
    // Gamepad keys are read by the Windows.Gaming.Input provider.
    if (key >= 0xC3 && key <= 0xDA) return;
    InputEvent event{.type = type, .key = static_cast<VirtualKey>(key),
                     .repeat = type == InputEvent::Type::kKeyDown && args.KeyStatus().WasKeyDown};
    listener_->OnInputEvent(event);
    args.Handled(event.handled);
  }

  winrt::handle wake_;
  CoreWindow window_{nullptr};
  DisplayInformation display_{nullptr};
  WindowSize backing_size_{};
  SystemNavigationManager navigation_{nullptr};
  CoreWindow::SizeChanged_revoker resize_;
  CoreWindow::VisibilityChanged_revoker visibility_;
  CoreWindow::Activated_revoker activation_;
  CoreWindow::Closed_revoker close_;
  CoreWindow::KeyDown_revoker key_down_;
  CoreWindow::KeyUp_revoker key_up_;
  CoreWindow::CharacterReceived_revoker character_;
  SystemNavigationManager::BackRequested_revoker back_;
  IUIEventListener* listener_ = nullptr;
  bool opened_ = false;
  bool focused_ = false;
  bool visible_ = false;
  bool closed_ = false;
};

std::unique_ptr<IDriver> CreateDriver() { return std::make_unique<CoreWindowDriver>(); }
constexpr std::array kDrivers{DriverRegistration{DriverType::kUI, "uwp", {}, &CreateDriver}};

}  // namespace

class CoreWindowProvider final : public IModule, public IDriverModule {
 public:
  REX_MODULE_SERVES(::rex::IDriverModule)
  std::string_view GetName() const override { return "rexui-uwp"; }
  Result<void> Connect(IInterfaceFactory&) override {
    rex::memory::SetTagName(kUI, "UI");
    return Ok();
  }
  void Disconnect() override {}
  Result<void> Init() override { return Ok(); }
  void Shutdown() override {}
  IInterface* QueryInterface(std::string_view name, u32 version) override {
    return FindModuleInterface<IDriverModule>(*this, name, version);
  }
  std::span<const DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace rex::ui::uwp

REX_DECLARE_MODULE(rex::ui::uwp::CoreWindowProvider)
