// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project

#include <cstdlib>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#if !defined(RB_BLITZ_XBOX_UWP)
#include <shellapi.h>
#endif
#elif defined(RB_BLITZ_IOS)
#include "platform/ios_runtime.h"
#include "platform/ios_startup.h"
#elif defined(__APPLE__)
#include <crt_externs.h>
#endif

#include "generated/default/rb_blitz_init.h"

#if defined(RB_BLITZ_XBOX_UWP)
// Parse the guest CPU intrinsics before C++/WinRT exposes Clang's CPUID macro.
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Core.h>
#include "platform/xbox_importer.h"
#include "ui/xbox_app_mode.h"
#endif

#include "platform/game_restart.h"
#include "platform/window_host.h"
#include "rb_blitz_app.h"

#if defined(RB_BLITZ_ANDROID)
#include <SDL3/SDL_log.h>
#include "platform/android_paths.h"
#endif

#if defined(RB_BLITZ_IOS)
#define SDL_MAIN_HANDLED
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
#include <SDL3/SDL_main.h>
#endif

#if defined(RB_BLITZ_XBOX_UWP)
namespace {

using namespace winrt::Windows::ApplicationModel::Core;
using winrt::Windows::UI::Core::CoreWindow;

struct XboxView : winrt::implements<XboxView, IFrameworkViewSource, IFrameworkView> {
  IFrameworkView CreateView() { return *this; }

  void Initialize(const CoreApplicationView& view) {
    activation_ = view.Activated(winrt::auto_revoke, [](const auto&, const auto&) {
      CoreWindow::GetForCurrentThread().Activate();
    });
  }

  void SetWindow(const CoreWindow&) {}
  void Load(const winrt::hstring&) {}

  void Run() {
    exit_code = rex::app::detail::RunGuarded([] {
      namespace xbox = rb_blitz::platform::xbox;
      auto storage = xbox::FindGameStorage();
      if (const auto limit = rb_blitz::ui::XboxAppModeMemoryLimit()) {
        RbBlitzApp::InitializeEarlyLocale();
        return rb_blitz::ui::RunXboxAppModeDialog(*limit, storage);
      }
      if (storage.game_root.empty()) {
        RbBlitzApp::InitializeEarlyLocale();
        const auto sources = xbox::FindImportSources(storage.local_state);
        if (!rb_blitz::ui::RunXboxSetupDialog(storage.local_state, sources)) return 0;
        storage = xbox::FindGameStorage();
        if (storage.game_root.empty()) return 1;
      }
      RbBlitzApp app(std::move(storage));
      return app.RunEntry(rex::CLIArgList::Parse(std::span<const std::string>{}));
    });
    CoreApplication::Exit();
  }

  void Uninitialize() { activation_.revoke(); }

  int exit_code = 1;

 private:
  CoreApplicationView::Activated_revoker activation_;
};

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  return rex::app::detail::RunGuarded([] {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    const auto view = winrt::make_self<XboxView>();
    CoreApplication::Run(view.as<IFrameworkViewSource>());
    return view->exit_code;
  });
}
#elif defined(RB_BLITZ_ANDROID)
namespace {

rb_blitz::platform::AndroidPaths android_paths;

}  // namespace

const rb_blitz::platform::AndroidPaths& rb_blitz::platform::AndroidAppPaths() {
  return android_paths;
}

int main(int argc, char** argv) {
  return rex::app::detail::RunGuarded([&] {
    using rb_blitz::platform::AndroidPaths;
    constexpr struct {
      std::string_view prefix;
      std::filesystem::path AndroidPaths::*field;
    } options[] = {
        {"--android-game-root=", &AndroidPaths::game},
        {"--android-user-root=", &AndroidPaths::user},
        {"--android-cache-root=", &AndroidPaths::cache},
        {"--android-resource-root=", &AndroidPaths::resources},
    };
    AndroidPaths paths;
    constexpr std::string_view version_prefix = "--android-initial-version=";
    for (int index = 1; index < argc; ++index) {
      const std::string_view argument(argv[index]);
      if (argument.starts_with(version_prefix)) {
        paths.initial_version = argument.substr(version_prefix.size());
        continue;
      }
      if (argument == "--android-completed-setup=true") {
        paths.completed_setup = true;
        continue;
      }
      for (const auto& option : options) {
        if (argument.starts_with(option.prefix)) {
          paths.*option.field = argument.substr(option.prefix.size());
          break;
        }
      }
    }
    for (const auto& option : options) {
      if (!(paths.*option.field).is_absolute()) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "BlitzActivity did not supply %.*s",
                     static_cast<int>(option.prefix.size()), option.prefix.data());
        return 1;
      }
    }
    android_paths = std::move(paths);
    RbBlitzApp app;
    return app.RunEntry(rex::CLIArgList::Parse(std::span<const std::string>{}));
  });
}
#elif defined(RB_BLITZ_IOS)
int main(int argc, char** argv) {
  rb_blitz::platform::InstallIOSQuickActions();
  return SDL_RunApp(argc, argv, [](int count, char** arguments) {
    return rex::app::detail::RunGuarded([&] {
      RbBlitzApp app;
      return app.RunEntry(rex::CLIArgList::Parse(count, arguments));
    });
  }, nullptr);
}
#else
int RunRbBlitz(RbBlitzApp& app, const rex::CLIArgList& args) { return app.RunEntry(args); }
REX_TITLE_APP_MAIN(RbBlitzApp, RunRbBlitz)
#endif

// Run the process handoff before SDK initialization so two titles never mount one save tree.

std::vector<std::string> rb_blitz::platform::CommandLineArguments() {
#if defined(RB_BLITZ_XBOX_UWP) || defined(RB_BLITZ_ANDROID)
  return {};
#elif defined(_WIN32)
  int count = 0;
  wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
  std::vector<std::string> out;
  if (wide == nullptr) {
    return out;
  }
  out.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
    std::string text;
    if (bytes > 1) {
      text.resize(static_cast<size_t>(bytes));
      WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, text.data(), bytes, nullptr, nullptr);
      text.pop_back();
    }
    out.push_back(std::move(text));
  }
  LocalFree(wide);
  return out;
#elif defined(RB_BLITZ_IOS)
  return IOSCommandLineArguments();
#elif defined(__APPLE__)
  std::vector<std::string> out;
  const int count = *_NSGetArgc();
  char* const* arguments = *_NSGetArgv();
  if (arguments == nullptr) return out;
  out.reserve(static_cast<size_t>(count));
  for (int index = 0; index < count; ++index) out.emplace_back(arguments[index]);
  return out;
#elif defined(__linux__)
  // /proc preserves the original argv bytes, including arguments with spaces. Read it before
  // the SDK entry point so a restart child cannot mount the game beside its parent.
  std::ifstream input("/proc/self/cmdline", std::ios::binary);
  std::vector<std::string> out;
  std::string argument;
  while (std::getline(input, argument, '\0')) out.push_back(argument);
  return out;
#else
#error Restart bootstrap needs a command-line implementation for this platform.
#endif
}

#if !defined(RB_BLITZ_XBOX_UWP) && !defined(RB_BLITZ_ANDROID)
namespace {

constexpr int kBootstrapRefusedExitCode = 2;

struct RestartBootstrap {
  RestartBootstrap() {
    std::vector<std::string> arguments = rb_blitz::platform::CommandLineArguments();
    rb_blitz::platform::window_host::Bootstrap(arguments);
    std::vector<const char*> argv;
    argv.reserve(arguments.size());
    for (const std::string& argument : arguments) {
      argv.push_back(argument.c_str());
    }
    const rb_blitz::platform::BootstrapResult result = rb_blitz::platform::RunBootstrap(
        static_cast<int>(argv.size()), argv.data(), /*waiter=*/nullptr);
    if (result.action == rb_blitz::platform::BootstrapAction::kNone && !result.error.empty()) {
      // The parent is still alive, or its identity could not be confirmed. Starting the title now
      // would be the second instance Â§8 forbids.
#if defined(_WIN32)
      ExitProcess(kBootstrapRefusedExitCode);
#else
      std::_Exit(kBootstrapRefusedExitCode);
#endif
    }
    if (result.action == rb_blitz::platform::BootstrapAction::kNone) return;
    // The parent is gone: this process is the game, and it boots normally from here.
  }
};

// Runs before the SDK's platform entry point; see the comment above.
#if !defined(RB_BLITZ_IOS)
const RestartBootstrap g_restart_bootstrap;
#endif

}  // namespace
#endif
