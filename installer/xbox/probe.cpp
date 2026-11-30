#include "probe_audio.h"
#include "probe_memory.h"
#include "probe_presenter.h"
#include "probe_storage.h"

#include <windows.h>
#include <d3d12.h>

#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.Profile.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

using namespace winrt;
using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::Gaming::Input;
using namespace Windows::Storage;
using namespace Windows::System;
using namespace Windows::System::Profile;
using namespace Windows::UI::Core;

namespace {

std::wstring FormatResult(HRESULT result) {
  wchar_t text[11]{};
  swprintf_s(text, L"0x%08X", static_cast<unsigned>(result));
  return text;
}

std::wstring CollectModuleDiagnostics() {
  const auto module = LoadPackagedLibrary(L"rb_blitz_xbox_probe_module.dll", 0);
  if (!module) {
    return L"Packaged module result: FAIL (LoadPackagedLibrary, Win32 " +
           std::to_wstring(GetLastError()) + L")\r\n";
  }
  using GetAbi = std::uint32_t (*)() noexcept;
  const auto get_abi = reinterpret_cast<GetAbi>(GetProcAddress(module, "RbBlitzProbeModuleAbi"));
  const auto lookup_error = get_abi ? ERROR_SUCCESS : GetLastError();
  const auto abi = get_abi ? get_abi() : 0;
  if (!FreeLibrary(module)) {
    return L"Packaged module result: FAIL (FreeLibrary, Win32 " +
           std::to_wstring(GetLastError()) + L")\r\n";
  }
  if (lookup_error != ERROR_SUCCESS) {
    return L"Packaged module result: FAIL (GetProcAddress, Win32 " +
           std::to_wstring(lookup_error) + L")\r\n";
  }
  return abi == 1 ? L"Packaged module result: PASS (loaded export, ABI 1)\r\n"
                  : L"Packaged module result: FAIL (unexpected module ABI)\r\n";
}

hstring CollectDiagnostics() {
  const auto version = std::stoull(AnalyticsInfo::VersionInfo().DeviceFamilyVersion().c_str());
  std::wstring report = L"Device family: ";
  report += AnalyticsInfo::VersionInfo().DeviceFamily().c_str();
  report += L"\r\nOS version: " + std::to_wstring(version >> 48) + L"." +
            std::to_wstring((version >> 32) & 0xffff) + L"." +
            std::to_wstring((version >> 16) & 0xffff) + L"." +
            std::to_wstring(version & 0xffff);
  report += L"\r\nAppMemoryUsageLimit bytes: " + std::to_wstring(MemoryManager::AppMemoryUsageLimit());
  report += L"\r\nAppMemoryUsage bytes: " + std::to_wstring(MemoryManager::AppMemoryUsage());

  com_ptr<ID3D12Device> device;
  const auto result = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(device.put()));
  report += L"\r\nD3D12CreateDevice (11.0) HRESULT: " + FormatResult(result);
  if (SUCCEEDED(result)) {
    constexpr D3D_SHADER_MODEL requested_models[] = {
        D3D_SHADER_MODEL_6_4, D3D_SHADER_MODEL_6_3, D3D_SHADER_MODEL_6_2,
        D3D_SHADER_MODEL_6_1, D3D_SHADER_MODEL_6_0, D3D_SHADER_MODEL_5_1};
    for (const auto requested : requested_models) {
      D3D12_FEATURE_DATA_SHADER_MODEL shader_model{requested};
      if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shader_model,
                                                sizeof(shader_model)))) {
        const auto model = static_cast<unsigned>(shader_model.HighestShaderModel);
        report += L"\r\nShader model (probe ceiling 6.4): " +
                  std::to_wstring(model >> 4) + L"." + std::to_wstring(model & 0xf);
        break;
      }
    }
    D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options,
                                              sizeof(options)))) {
      report += L"\r\nResource binding tier: " + std::to_wstring(options.ResourceBindingTier);
      report += L"\r\nTiled resources tier: " + std::to_wstring(options.TiledResourcesTier);
    }
    D3D12_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT address_support{};
    if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT,
                                              &address_support, sizeof(address_support)))) {
      report += L"\r\nGPU VA bits per resource: " +
                std::to_wstring(address_support.MaxGPUVirtualAddressBitsPerResource);
      report += L"\r\nGPU VA bits per process: " +
                std::to_wstring(address_support.MaxGPUVirtualAddressBitsPerProcess);
    }
  }
  return hstring{report + L"\r\n"};
}

Windows::Foundation::IAsyncAction WriteDiagnostics(hstring report) {
  const auto file = co_await ApplicationData::Current().LocalFolder().CreateFileAsync(
      L"xbox-probe.txt", CreationCollisionOption::ReplaceExisting);
  co_await FileIO::WriteTextAsync(file, report);
}

struct ProbeView : implements<ProbeView, IFrameworkViewSource, IFrameworkView> {
  IFrameworkView CreateView() { return *this; }

  void Initialize(const CoreApplicationView& view) {
    view.Activated([](const auto&, const auto&) { CoreWindow::GetForCurrentThread().Activate(); });
    suspending_ = CoreApplication::Suspending(auto_revoke, [this](const auto&, const auto&) {
      suspended_ = true;
      ++suspend_events_;
    });
    resuming_ = CoreApplication::Resuming(auto_revoke, [this](const auto&, const auto&) {
      suspended_ = false;
      ++resume_events_;
    });
  }

  void SetWindow(const CoreWindow& window) {
    closed_event_ = window.Closed(auto_revoke, [this](const auto&, const auto&) { closed_ = true; });
  }

  void Load(const hstring&) {}

  void Run() {
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;
    const auto window = CoreWindow::GetForCurrentThread();
    const auto dispatcher = window.Dispatcher();
    auto baseline = std::wstring{CollectDiagnostics().c_str()};
    baseline += CollectGuestMemoryDiagnostics();
    baseline += CollectStorageDiagnostics();
    baseline += CollectModuleDiagnostics();
    std::optional<ProbePresenter> presenter;
    std::optional<ProbeAudio> audio;
    HRESULT present_result = S_OK;
    HRESULT audio_result = S_OK;
    HRESULT gamepad_result = S_OK;
    bool audio_playing = false;
    bool a_held = false;
    unsigned frames = 0;
    unsigned gamepad_count = 0;
    unsigned gamepad_changes = 0;
    unsigned a_presses = 0;
    unsigned audio_resumes = 0;
    unsigned observed_resume = 0;
    Windows::Foundation::IAsyncAction diagnostics{nullptr};
    auto next_report = Clock::now();

    try {
      audio.emplace();
    } catch (const hresult_error& error) {
      audio_result = error.code();
    }

    while (!closed_) {
      dispatcher.ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
      if (closed_) break;
      const bool foreground = window.Visible() && !suspended_;
      if (audio && foreground) {
        try {
          const auto resumed = resume_events_.load();
          if (observed_resume != resumed) {
            audio->Stop();
            audio_playing = false;
            observed_resume = resumed;
          }
          if (!audio_playing) {
            audio->Start();
            audio_playing = true;
            ++audio_resumes;
          }
        } catch (const hresult_error& error) {
          audio_result = error.code();
          audio.reset();
        }
      } else if (audio && audio_playing) {
        audio->Stop();
        audio_playing = false;
      }

      if (foreground) {
        try {
          const auto pads = Gamepad::Gamepads();
          const auto count = pads.Size();
          if (count != gamepad_count) ++gamepad_changes;
          gamepad_count = count;
          const bool pressed = count > 0 &&
              (pads.GetAt(0).GetCurrentReading().Buttons & GamepadButtons::A) != GamepadButtons::None;
          if (pressed && !a_held) ++a_presses;
          a_held = pressed;
          gamepad_result = S_OK;
        } catch (const hresult_error& error) {
          gamepad_result = error.code();
        }
        if (SUCCEEDED(present_result)) {
          try {
            if (!presenter) presenter.emplace(window);
            const float red = a_held ? 0.05f : 0.08f;
            const float green = a_held ? 0.65f : 0.10f;
            const float blue = gamepad_count && !a_held ? 0.55f : 0.12f;
            presenter->Present(red, green, blue);
            ++frames;
          } catch (const hresult_error& error) {
            present_result = error.code();
            presenter.reset();
          }
        }
      }

      if (Clock::now() >= next_report &&
          (!diagnostics || diagnostics.Status() != Windows::Foundation::AsyncStatus::Started)) {
        if (diagnostics && diagnostics.Status() == Windows::Foundation::AsyncStatus::Error) {
          OutputDebugStringW(hresult_error(diagnostics.ErrorCode()).message().c_str());
        }
        auto report = baseline;
        report += L"Present HRESULT: " + FormatResult(present_result);
        report += L"\r\nPresented frames: " + std::to_wstring(frames);
        report += L"\r\nGamepad HRESULT: " + FormatResult(gamepad_result);
        report += L"\r\nGamepads connected: " + std::to_wstring(gamepad_count);
        report += L"\r\nController count changes: " + std::to_wstring(gamepad_changes);
        report += L"\r\nA presses: " + std::to_wstring(a_presses);
        report += L"\r\nAudio HRESULT: " + FormatResult(audio_result);
        report += L"\r\nAudio starts: " + std::to_wstring(audio_resumes);
        report += L"\r\nAudio samples played: " + std::to_wstring(audio ? audio->SamplesPlayed() : 0);
        report += L"\r\nSuspend events: " + std::to_wstring(suspend_events_.load());
        report += L"\r\nResume events: " + std::to_wstring(resume_events_.load());
        diagnostics = WriteDiagnostics(hstring{report + L"\r\n"});
        next_report = Clock::now() + 1s;
      }
      if (!foreground) {
        dispatcher.ProcessEvents(CoreProcessEventsOption::ProcessOneAndAllPending);
      } else if (!presenter) {
        Sleep(16);
      }
    }
  }

  void Uninitialize() {
    closed_event_.revoke();
    resuming_.revoke();
    suspending_.revoke();
  }

  CoreApplication::Suspending_revoker suspending_;
  CoreApplication::Resuming_revoker resuming_;
  CoreWindow::Closed_revoker closed_event_;
  std::atomic_bool suspended_ = false;
  std::atomic_uint suspend_events_ = 0;
  std::atomic_uint resume_events_ = 0;
  bool closed_ = false;
};

}  // namespace

int __stdcall wWinMain(HINSTANCE, HINSTANCE, wchar_t*, int) {
  init_apartment(apartment_type::multi_threaded);
  CoreApplication::Run(make<ProbeView>());
  return 0;
}
