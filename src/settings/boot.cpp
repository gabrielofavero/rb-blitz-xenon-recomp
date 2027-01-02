// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The implementation of src/settings/boot.h - see that file for the ordering and for the two open
// items this pass states instead of guessing.

#include "settings/boot.h"
#include "fs/path_policy.h"
#include "platform/desktop_portable_paths.h"
#include "hooks/anti_aliasing_runtime.h"
#include "settings/ios_defaults.h"
#if defined(RB_BLITZ_ANDROID)
#include "platform/android_paths.h"
#endif
#if defined(RB_BLITZ_IOS)
#include "platform/ios_display.h"
#include "platform/ios_render_budget.h"
#include "platform/ios_startup.h"
#endif
#if defined(RB_BLITZ_IOS_IMPORTER)
#include "platform/ios_importer.h"
#endif
#if defined(RB_BLITZ_XBOX_UWP)
#include <windows.h>
#include <GamingDeviceInformation.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>
#else
#include <SDL3/SDL.h>
#endif
#include "settings/display_runtime.h"
#if defined(__APPLE__) && !defined(RB_BLITZ_IOS)
#include "settings/display_probe_mac.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "settings/runtime_settings.h"
#include <rex/platform/file.h>
#include <rex/platform.h>
#include "settings/runtime_values.h"
#include "settings/graphics_settings.h"
#include "settings/resolution_profiles.h"
#include "settings/mobile_render_budget.h"
#include <rex/logging/log_category.h>
#include <rex/platform/dynlib.h>

#include "hooks/settings_bridge_hooks.h"
#include "hooks/hud_layout.h"
#include "hooks/offline_powerups.h"
#include "hooks/render_settings.h"
#include "hooks/ultimate.h"
#include "library/song_management.h"
#include "localization/catalog.h"
#include "profile/profile.h"
#include "profile/profile_apply.h"
#include "profile/profile_path.h"
#include "settings/cvars.h"
#include "settings/hot_apply.h"
#include "settings/schema.h"
#if defined(RB_BLITZ_IOS)
#include "settings/title_defaults.h"
#endif
#include "store/store_settings.h"
#include "settings/window_policy.h"
#include "platform/mobile_window_geometry.h"
#include "settings/portrait_render_target.h"



#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
rb_blitz::settings::MobileRenderBudget rb_blitz::settings::CurrentMobileRenderBudget() {
#if defined(RB_BLITZ_IOS)
  return platform::IOSRenderBudget(false);
#elif defined(RB_BLITZ_XBOX_UWP)
  MobileRenderBudget budget;
  try {
    using winrt::Windows::System::MemoryManager;
    const auto limit = MemoryManager::AppMemoryUsageLimit();
    budget.app_headroom_bytes = limit - std::min(limit, MemoryManager::AppMemoryUsage());
    budget.gpu_headroom_bytes = budget.app_headroom_bytes;
  } catch (const winrt::hresult_error&) {
  }
  return budget;
#else
  MobileRenderBudget budget;
  std::ifstream memory("/proc/meminfo");
  for (std::string key; memory >> key;) {
    if (key == "MemTotal:" || key == "MemAvailable:") {
      uint64_t kib = 0;
      if (!(memory >> kib)) return {};
      if (key == "MemTotal:") budget.physical_memory_bytes = kib * 1024;
      else budget.app_headroom_bytes = kib * 1024;
    }
    memory.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    if (budget.physical_memory_bytes && budget.app_headroom_bytes) break;
  }
  // Budget conservatively from the unified memory reported by Android.
  budget.app_headroom_bytes = std::min(budget.app_headroom_bytes, budget.physical_memory_bytes / 3);
  budget.gpu_headroom_bytes = std::min(budget.app_headroom_bytes, budget.physical_memory_bytes / 4);
  return budget;
#endif
}
#endif

namespace rb_blitz::settings::boot {
namespace {

// The process-wide instance. Owned by the app; the hooks that need the store (the menu-rows seam)
// reach it here rather than through a second global.
SettingsBoot* g_current = nullptr;

// The cvars this module writes are read and written **by name** on purpose: their storage lives with
// their definition (`launcher_profile` in src/profile/profile_apply.cpp, `dlc_root` in
// src/hooks/dlc.cpp, `user_data_root` in the runtime's own flags), and a `REXCVAR_DECLARE` here would
// ask the linker for storage another translation unit keeps private. The registry is the interface.

// The anisotropic step this project has actually run: the retired Controller Settings row's own default
// (`anisotropic_override = 3`, i.e. 4x), which every measured boot in this repository used. It is
// **not** a device probe - P4's probing item is still open - and it is deliberately conservative:
// the ceiling only bounds what the menu may offer, so shipping a ceiling this project has run is
// safer than offering a step nothing has.
constexpr int32_t kShippedFilteringCeiling = 3;

// The backends the GPU plugin was compiled with, from the build's own switch: CMakeLists.txt passes
// the same `REXGLUE_USE_D3D12`/`REXGLUE_USE_VULKAN` values the plugin is built from and the
// Controller Settings's Renderer row reads (`--backends=`), so the three cannot disagree about what the plugin
// contains. A target that compiles this file without that definition (a unit-test build) reports the
// backend this project has always shipped.
#if !defined(RBBLITZ_BACKENDS)
#if defined(_WIN32)
#define RBBLITZ_BACKENDS "d3d12"
#else
#define RBBLITZ_BACKENDS "vulkan"
#endif
#endif

std::vector<std::string_view> ShippedBackends() {
  std::vector<std::string_view> out;
  const std::string_view list = RBBLITZ_BACKENDS;
  for (std::size_t start = 0; start < list.size();) {
    const std::size_t comma = list.find(',', start);
    const std::string_view token =
        comma == std::string_view::npos ? list.substr(start) : list.substr(start, comma - start);
    if (!token.empty()) out.push_back(token);
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return out;
}

// The backend an unnamed/"any" choice lands on, and the one the boot names when nobody named one.
#if defined(_WIN32)
constexpr char kFallbackBackend[] = "d3d12";
#else
constexpr char kFallbackBackend[] = "vulkan";
#endif

// True when the Vulkan loader is present and looks like a loader - the same check
// `RbBlitzApp::SelectGpuBackend` makes before committing to the backend. The SDK opens the loader
// at run time rather than linking it, so "the plugin was built with Vulkan" and "this machine can
// run Vulkan" are different facts: with no loader, a Vulkan boot builds a Vulkan system and only
// fails inside presentation setup, where there is nothing left to fall back to.
bool VulkanLoaderIsUsable() {
#if defined(RB_BLITZ_XBOX_UWP)
  return false;
#else
#if defined(_WIN32)
  constexpr const char* kVulkanLoader="vulkan-1.dll";
#elif defined(__APPLE__)
  constexpr const char* kVulkanLoader="libvulkan.1.dylib";
#elif defined(RB_BLITZ_ANDROID)
  constexpr const char* kVulkanLoader="libvulkan.so";
#else
  constexpr const char* kVulkanLoader="libvulkan.so.1";
#endif
  rex::platform::DynamicLibrary loader;
#if defined(RB_BLITZ_IOS)
  const auto framework = rex::platform::GetExecutableFolder() /
      "Frameworks" / "MoltenVK.framework" / "MoltenVK";
  if (!loader.Load(framework)) return false;
#else
  if (!loader.Load(kVulkanLoader)) return false;
#endif
  return loader.GetRawSymbol("vkGetInstanceProcAddr") != nullptr;
#endif
}

// Called on the SDK's configuration/UI owner thread. Validate both settings
// before writing either; a pending restart edit is not an active draw scale.
bool WriteUniformScale(int32_t value, rex::SettingLayer layer) {
  const auto text=std::to_string(value);
  for (const auto* name : {"gpu.resolution_scale_x","gpu.resolution_scale_y"}) {
    auto setting=REX_SETTINGS().Find(name);
    if (!setting || (*setting)->IsFrozen() || (*setting)->GetLayer()>layer || !(*setting)->Check(text))
      return false;
  }
  for (const auto* name : {"gpu.resolution_scale_x","gpu.resolution_scale_y"})
    if (!WriteRuntimeSetting(name,text,layer).accepted()) return false;
  return UniformResolutionScale()==value;
}

std::string BoolText(const bool value) { return value ? "true" : "false"; }
std::string PathText(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return {text.begin(), text.end()};
}

#if defined(RB_BLITZ_XBOX_UWP)
XboxModel DetectXboxModel() {
  GAMING_DEVICE_MODEL_INFORMATION model{};
  if (FAILED(GetGamingDeviceModelInformation(&model))) return XboxModel::kOther;
  switch (model.deviceId) {
    case GAMING_DEVICE_DEVICE_ID_XBOX_SERIES_X:
    case GAMING_DEVICE_DEVICE_ID_XBOX_SERIES_X_DEVKIT: return XboxModel::kSeriesX;
    case GAMING_DEVICE_DEVICE_ID_XBOX_SERIES_S: return XboxModel::kSeriesS;
    case GAMING_DEVICE_DEVICE_ID_XBOX_ONE_X:
    case GAMING_DEVICE_DEVICE_ID_XBOX_ONE_X_DEVKIT: return XboxModel::kOneX;
    default: return XboxModel::kOther;
  }
}
#endif

// This query is independent of the game's window and the DLC library. It performs no
// benchmark or device creation, so saved preferences can be applied on the fast boot path.
void ProbeDisplay(CapabilityInputs& inputs) {
#if defined(RB_BLITZ_XBOX_UWP)
  try {
    const auto window = winrt::Windows::UI::Core::CoreWindow::GetForCurrentThread();
    if (!window) return;
    const auto bounds = window.Bounds();
    const auto scale = winrt::Windows::Graphics::Display::DisplayInformation::GetForCurrentView()
                           .RawPixelsPerViewPixel();
    const auto width = static_cast<int32_t>(bounds.Width * scale);
    const auto height = static_cast<int32_t>(bounds.Height * scale);
    if (width > 0 && height > 0) {
      inputs.primary_display_size = {width, height};
      inputs.primary_display_id = "xbox:corewindow";
      inputs.display_enumeration_available = true;
      inputs.display_modes.push_back(inputs.primary_display_size);
    }
  } catch (const winrt::hresult_error& error) {
    REXLOG_WARN("Xbox display metrics are unavailable: {}", winrt::to_string(error.message()));
  }
#elif defined(_WIN32)
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) {
    inputs.display_enumeration_available = true;
    inputs.primary_display_id = "primary";
    inputs.primary_display_size = {static_cast<int32_t>(mode.dmPelsWidth),
                                   static_cast<int32_t>(mode.dmPelsHeight)};
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &mode); ++i) {
      inputs.display_modes.push_back({static_cast<int32_t>(mode.dmPelsWidth),
                                      static_cast<int32_t>(mode.dmPelsHeight)});
    }
  }
#elif defined(RB_BLITZ_IOS)
  // Settings boot runs before SDL video initialization. Query UIKit directly;
  // an unavailable SDL mode here otherwise authors every phone as 9:16.
  const auto [width, height] = platform::IOSNativeDisplaySize();
  if (width > 0 && height > 0) {
    inputs.primary_display_size = {width, height};
    inputs.primary_display_id = "ios:main";
    inputs.display_enumeration_available = true;
    inputs.display_modes.push_back(inputs.primary_display_size);
  }
#elif defined(__APPLE__)
  ProbeMacDisplay(inputs);
#else
#if defined(RB_BLITZ_ANDROID)
  // SDLActivity supplies display metrics before starting the native thread.
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return;
#endif
  const SDL_DisplayID display = SDL_GetPrimaryDisplay();
  const SDL_DisplayMode* mode = display ? SDL_GetCurrentDisplayMode(display) : nullptr;
  if (mode) {
    const float density = mode->pixel_density > 0 ? mode->pixel_density : 1.0f;
    inputs.primary_display_size = {int32_t(mode->w * density), int32_t(mode->h * density)};
    inputs.primary_display_id = "sdl:" + std::to_string(display);
    inputs.display_enumeration_available = true;
    inputs.display_modes.push_back(inputs.primary_display_size);
  }
#if defined(RB_BLITZ_ANDROID)
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
#endif
#endif
}

// --- P2: the desktop the game window has to fit into --------------------------------------------
//
// Win32 rather than SDL, for the same reason ProbeDisplay is Win32: this translation unit is the
// game's own half and already asks the display through the OS. The frame metrics come from the very
// function the window manager uses to turn a client rectangle into a window rectangle for a
// WS_OVERLAPPEDWINDOW, so the fit is measured against the real decorations rather than a guess.
//
// `monitor` is the SDK's own cvar (0 = system default, 1 = primary, 2.. = the enumeration order its
// window code uses); a value naming no display leaves the metrics unavailable, and an unavailable
// measurement means no fit at all rather than a fit against the wrong screen.

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)

BOOL CALLBACK CollectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
  reinterpret_cast<std::vector<HMONITOR>*>(data)->push_back(monitor);
  return TRUE;
}

// What a decorated window adds to its client area, at `dpi`. The DPI-aware entry point is resolved
// at run time: it is the correct one on any Windows that has it, and the call below it is the
// system-DPI approximation for the Windows versions that do not.
bool FrameExtentForDpi(const UINT dpi, DisplayMode* out) {
  RECT frame{0, 0, 0, 0};
  using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
  static const AdjustForDpiFn adjust_for_dpi = reinterpret_cast<AdjustForDpiFn>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
  if (adjust_for_dpi != nullptr) {
    if (adjust_for_dpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi) == FALSE) {
      return false;
    }
  } else if (::AdjustWindowRectEx(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0) == FALSE) {
    return false;
  }
  out->width = int32_t(frame.right - frame.left);
  out->height = int32_t(frame.bottom - frame.top);
  return out->width > 0 && out->height > 0;
}

uint32_t SystemDpi() {
  using GetDpiForSystemFn = UINT(WINAPI*)();
  static const GetDpiForSystemFn get_dpi_for_system = reinterpret_cast<GetDpiForSystemFn>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForSystem"));
  if (get_dpi_for_system != nullptr) {
    if (const UINT dpi = get_dpi_for_system(); dpi != 0) {
      return dpi;
    }
  } else if (HDC screen = ::GetDC(nullptr); screen != nullptr) {
    const UINT dpi = static_cast<UINT>(::GetDeviceCaps(screen, LOGPIXELSX));
    ::ReleaseDC(nullptr, screen);
    if (dpi != 0) {
      return dpi;
    }
  }
  return 96;  // the medium DPI, i.e. 100%
}

DesktopMetrics ProbeDesktop(const int32_t monitor_index) {
  DesktopMetrics desktop;
  std::vector<HMONITOR> monitors;
  if (::EnumDisplayMonitors(nullptr, nullptr, CollectMonitor,
                            reinterpret_cast<LPARAM>(&monitors)) == FALSE ||
      monitors.empty()) {
    return desktop;
  }
  std::size_t index = 0;
  if (monitor_index > 1) {
    if (static_cast<std::size_t>(monitor_index - 1) >= monitors.size()) {
      return desktop;  // a display that is not there: measure nothing rather than the wrong screen
    }
    index = static_cast<std::size_t>(monitor_index - 1);
  }
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  if (::GetMonitorInfoW(monitors[index], &info) == FALSE) {
    return desktop;
  }
  const uint32_t dpi = SystemDpi();
  desktop.work_area = {int32_t(info.rcWork.right - info.rcWork.left),
                       int32_t(info.rcWork.bottom - info.rcWork.top)};
  if (!FrameExtentForDpi(dpi, &desktop.frame_extent)) {
    // No frame metrics means no fit: leaving `available` false is the honest answer.
    return desktop;
  }
  desktop.scale_percent = static_cast<uint32_t>(uint64_t(dpi) * 100 / 96);
  desktop.available = desktop.work_area.width > 0 && desktop.work_area.height > 0;
  return desktop;
}

#elif defined(__APPLE__) && !defined(RB_BLITZ_IOS)
DesktopMetrics ProbeDesktop(int32_t monitor_index) { return ProbeMacDesktop(monitor_index); }
#else
DesktopMetrics ProbeDesktop(int32_t) { return DesktopMetrics{}; }

#endif  // _WIN32

// The migration status as a word, for the log. P3 names the states; this is only their spelling.
const char* MigrationName(const MigrationStatus status) {
  switch (status) {
    case MigrationStatus::kNoLegacy: return "not needed (no legacy profile)";
    case MigrationStatus::kMigrated: return "done";
    case MigrationStatus::kAlreadyCurrent: return "already current";
    case MigrationStatus::kInterruptedResumed: return "resumed after an interruption";
    case MigrationStatus::kMalformedLegacy: return "refused (the legacy file is malformed)";
  }
  return "?";
}

std::string ListText(const std::vector<std::string>& list) {
  std::string out;
  for (const std::string& item : list) {
    if (!out.empty()) {
      out += ",";
    }
    out += item;
  }
  return out;
}

// The sources that outrank a config-rank write (ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§4.2: config < environment < command line).
bool HigherRank(const rex::SettingLayer source) {
  return source == rex::SettingLayer::kEnvironment || source == rex::SettingLayer::kCommandLine;
}

Source OverrideSourceFor(const rex::SettingLayer source) {
  switch (source) {
    case rex::SettingLayer::kEnvironment:
      return Source::kEnvironment;
    case rex::SettingLayer::kCommandLine:
      return Source::kCommandLine;
    default:
      // A later writer at the *same* rank: the game's own rb_blitz.toml, which the SDK loads right
      // after OnConfigurePaths and which therefore outranks this module's write by being later.
      return Source::kDeveloperConfig;
  }
}

class InstalledProviderSink final : public ProviderSink {
 public:
  InstalledProviderSink() : values_(::rb_blitz::ultimate::Provider().values) {}
  ProviderReadiness Readiness() const override {
    const auto& provider = ::rb_blitz::ultimate::Provider();
    return provider.payload_present && provider.shape.ok ? ProviderReadiness::kCompatible
                                                          : ProviderReadiness::kInactiveTarget;
  }
  std::map<SettingId, Value> ReadValues() const override { return values_; }
  ProviderSaveResult Save(const std::map<SettingId, Value>& values) override {
    ProviderSaveResult result;
    const auto& provider = ::rb_blitz::ultimate::Provider();
    if (!provider.payload_present || !provider.shape.ok) {
      result.error = "the Ultimate provider is not compatible";
      return result;
    }
    std::map<std::string, std::string> updates;
    if (!ultimate_adapter::EncodeProviderValues(values, &updates, &result.error)) return result;
    for (auto& [variable, encoded] : updates) {
      const auto choices = provider.choices.find(variable);
      if (choices == provider.choices.end()) continue;
      const auto found = std::find(choices->second.begin(), choices->second.end(), encoded);
      if (found == choices->second.end()) {
        result.error = "value absent from installed provider choices: " + variable;
        return result;
      }
      // Skyboxes store their selected position. Plots store their symbol or FALSE for Off.
      const ultimate_adapter::RowBinding* binding = ultimate_adapter::BindingForVariable(variable);
      if (binding != nullptr && binding->position_value) {
        if (binding->id == SettingId::kForcePlot) {
          if (found == choices->second.begin()) encoded = "FALSE";
        } else {
          encoded = std::to_string(found - choices->second.begin());
        }
      }
    }
    result.durable = ::rb_blitz::ultimate::SaveProvider(updates, &result.error);
    if (result.durable) for (const auto& [id, value] : values) values_[id] = value;
    return result;
  }
  ActionResult Invoke(SettingId, uint64_t) override {
    return {false, "achievements require confirmation on the guest thread"};
  }
 private:
  std::map<SettingId, Value> values_;
};

}  // namespace

SettingsBoot::SettingsBoot() = default;

SettingsBoot::~SettingsBoot() {
  if (g_current == this) {
    g_current = nullptr;
  }
}

SettingsBoot* SettingsBoot::Current() { return g_current; }
void SettingsBoot::SetCurrent(SettingsBoot* boot) { g_current = boot; }

Value SettingsBoot::BootResolutionProfile(SettingId id) const {
  const auto automatic = mobile_automatic_profiles_.find(id);
  return automatic == mobile_automatic_profiles_.end() ? service_->EffectiveValue(id)
                                                       : automatic->second;
}

bool SettingsBoot::MobileRenderScaleHighRisk([[maybe_unused]] SettingId id,
                                            [[maybe_unused]] const Value& candidate) const {
#if defined(RB_BLITZ_XBOX_UWP)
  // Xbox changes tiers through the video mode setting.
  return false;
#else
  const auto release = schema::CurrentReleaseSettings();
  if (!service_ || !schema::UsesDeviceRenderScale(release)) return false;
  const bool entering_manual = id == SettingId::kMobileRenderScaleMode &&
      candidate.kind == ValueKind::kEnum && candidate.text == "manual";
  if (!entering_manual && (!IsMobileResolutionProfile(id) ||
      candidate.kind != ValueKind::kInt || candidate.integer < 5 ||
      candidate.integer > std::numeric_limits<int>::max() ||
      !IsDeviceRenderScaleValue(static_cast<int>(candidate.integer)))) return false;

  const auto geometry = platform::CurrentMobileWindowGeometry();
  const auto native = geometry.version
      ? MobileModeDisplayBasis({geometry.drawable_width, geometry.drawable_height})
      : service_->ResolutionProfileDisplay();
  const auto portrait_for = [&](SettingId id) {
    if (schema::UsesMobileWindowOrientation(release))
      return geometry.version && geometry.IsPortrait();
    return schema::IsMobile(release) && service_->EffectiveValue(id).text == "portrait";
  };
  const bool interface_portrait = portrait_for(SettingId::kInterfaceOrientation);
  const bool gameplay_portrait = portrait_for(SettingId::kGameplayOrientation);
  const auto selected = [&](SettingId profile, bool portrait) {
    const auto value = id == profile ? candidate : service_->RequestedValue(profile);
    return ReconcileDeviceRenderScale(static_cast<int>(value.integer), native, portrait);
  };
  // Live edits use the already allocated backend capacity. Restoring Manual
  // from a preset takes effect on next boot at the saved pair's own capacity.
  const bool may_apply_live = !entering_manual && !MobileRenderScaleAutomatic();
  const auto plan = [&](bool menu_portrait, bool song_portrait, int minimum_capacity) {
    return PlanMobileRenderExtents(native, menu_portrait, song_portrait,
        selected(SettingId::kInterfaceRenderScale, menu_portrait),
        selected(SettingId::kGameplayRenderScale, song_portrait), minimum_capacity);
  };
  auto extents = may_apply_live
      ? plan(InterfacePortraitEnabled(), GameplayPortraitEnabled(), std::max(1, screen_plan_.draw_scale))
      : plan(interface_portrait, gameplay_portrait, 1);
  DisplayMode existing;
  if (may_apply_live && extents.capacity == screen_plan_.draw_scale) {
    const auto width = BootRenderWidth();
    const auto height = BootRenderHeight();
    existing.width = (width ? width : height * 16 / 9) * extents.capacity;
    existing.height = height * extents.capacity;
  }

  MobileRenderBudget budget;
#if defined(RB_BLITZ_IOS)
  budget = platform::IOSRenderBudget(false);
#endif
  const auto running_aa = running_values_.find(SettingId::kAntiAliasing);
  const bool native_msaa = service_->EffectiveValue(SettingId::kAntiAliasing).text == "native" ||
      (running_aa != running_values_.end() && running_aa->second.text == "native");
  const auto assess = [&](MobileRenderExtents target, DisplayMode previous) {
    return AssessMobileRenderRisk(target.interface_pixels, target.gameplay_pixels,
                                  native_msaa, target.capacity, budget, previous);
  };
  auto risk = assess(extents, existing);
  if (!risk.high && may_apply_live && (interface_portrait != InterfacePortraitEnabled() ||
                                       gameplay_portrait != GameplayPortraitEnabled())) {
    extents = plan(interface_portrait, gameplay_portrait, 1);
    risk = assess(extents, {});
  }
  REXLOG_INFO("render: manual assessment interface={}x{} gameplay={}x{} capacity={}x "
              "app={} MiB GPU={} MiB resolve_peak={} MiB high_risk={} reason={}",
              extents.interface_pixels.width, extents.interface_pixels.height,
              extents.gameplay_pixels.width, extents.gameplay_pixels.height, extents.capacity,
              budget.app_headroom_bytes >> 20, budget.gpu_headroom_bytes >> 20,
              risk.scaled_resolve_peak_bytes >> 20, risk.high, MobileRenderRiskReasonToken(risk.reason));
  return risk.high;
#endif
}

// ------------------------------------------------------------------------------------------------
// 1. OnConfigurePaths
// ------------------------------------------------------------------------------------------------

PathRoots SettingsBoot::ConfigurePaths(const std::filesystem::path& executable_dir,
                                       schema::ReleaseSettings release) {
  // --- identity, the path file and the legacy profile ---------------------------------------
  profile::ProfilePathInputs inputs = profile::ProfilePathInputsFromEnvironment(executable_dir);
  // The cvar is `launcher_profile` because the flag is `--launcher_profile` (src/profile/profile_apply.cpp).
  inputs.command_line_value = InspectRuntimeSetting("launcher_profile").active_value;
  paths_.settings_file = ResolveSettingsFile(inputs);
  paths_.paths_file = ResolvePathFile(executable_dir);
  paths_.legacy_profile = profile::ResolveProfilePath(inputs);
#if defined(RB_BLITZ_IOS)
  const auto restore_request = platform::IOSSettingsRestoreRequest();
#elif defined(RB_BLITZ_ANDROID)
  const auto restore_request = platform::AndroidAppPaths().user.parent_path() / "settings-restore";
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  const auto restored = ApplyQueuedSettingsRestore(restore_request, paths_.settings_file);
  if (restored.wrote) REXLOG_INFO("settings_recovery: applied mobile settings request");
  for (const auto& error : restored.errors) REXLOG_ERROR("settings_recovery: {}", error);
#endif

  path_file_ = LoadPathFile(paths_.paths_file);
  if (path_file_.status == PathFileResult::Status::kMalformed) {
    diagnostics_.push_back("paths.toml is malformed and was ignored: " + path_file_.error);
  }

  std::string why;
  std::optional<profile::Profile> legacy = profile::ReadProfile(&why);
  // A profile that is there but unreadable is reported and *not* imported from (contracts ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§4.3): the
  // person is told by Controller Settings, and the game keeps the compiled defaults rather than a
  // half-imported profile.
  const bool legacy_usable = why.empty();
  if (!legacy_usable) {
    diagnostics_.push_back("the profile could not be read: " + why);
  }

  store_available_ = !paths_.settings_file.empty();
  if (!store_available_) {
    diagnostics_.push_back(
        "nowhere to keep settings (no profile path, no app data folder); the legacy Controller Settings rows "
        "are this run's only source and the guest channel keeps its in-memory store");
  } else {
    // The service is created *here*, once the paths are known: it holds a copy of them, so building
    // it before the identity was resolved would have it write to the wrong file.
#if defined(RB_BLITZ_XBOX_UWP)
    if (DetectXboxModel() == XboxModel::kSeriesS)
      release.rules.at(SettingId::kMobileRenderScaleMode).default_value->text = "quality";
#endif
    service_ = std::make_unique<Service>(paths_, std::move(release));
    sink_ = std::make_unique<ServiceSink>(service_.get());
    service_->SetSongVisibilityActions(library::HiddenCount, [] {
      std::string error;
      const bool restored = library::UnhideAll(&error);
      if (!restored) REXLOG_WARN("song_management: unhide all failed: {}", error);
      return ActionResult{restored, std::move(error)};
    });
    // Migrate + load. This is the step that writes `settings.toml` for an existing installation: the
    // migration is staged, backed up and idempotent, and it owns only known fields.
    load_status_ = service_->Boot(legacy ? &*legacy : nullptr, path_file_.paths, &migration_,
                                  legacy_usable);
    if (load_status_ == DocumentStatus::kMalformed ||
        load_status_ == DocumentStatus::kUnsupportedVersion) {
      diagnostics_.push_back(
          "settings.toml was refused (malformed, or written by a newer build); the compiled "
          "defaults and the explicit sources apply, and the file is untouched");
    }
  }
  SeedStoreSettings();

  // --- capabilities -------------------------------------------------------------------------
  // What the boot can answer honestly today, and what it cannot: the display probe answers with the
  // primary mode, and each backend the build compiled gets a probe of its own. "Usable" is a real
  // check where this machine can answer one - the Vulkan loader, which the SDK opens at run time -
  // and the honest constant elsewhere (D3D12 is the path every measured boot of this project took;
  // there is nothing to detect before the plugin loads). A compiled backend this machine cannot run
  // is reported as such rather than offered, which is what keeps the Renderer row honest.
  CapabilityInputs cap_inputs;
#if defined(RB_BLITZ_XBOX_UWP)
  try {
    cap_inputs.system_memory_mb = winrt::Windows::System::MemoryManager::ExpectedAppMemoryUsageLimit() /
                                  (1024 * 1024);
  } catch (const winrt::hresult_error& error) {
    REXLOG_WARN("Xbox app memory limit is unavailable: {}", winrt::to_string(error.message()));
  }
#else
  cap_inputs.system_memory_mb = uint64_t(SDL_GetSystemRAM());
#endif
  const unsigned cpus = std::thread::hardware_concurrency();
  cap_inputs.logical_processors = cpus == 0 ? 1u : static_cast<uint32_t>(cpus);
  ProbeDisplay(cap_inputs);
  // The stable title modes are 960x540 and 1280x720. Larger output modes come
  // from the backend's integer draw scale, not a larger guest EDRAM allocation.
  render_limits_ = TitleRenderPath();
#if defined(RB_BLITZ_IOS)
  render_limits_.scales = {1};
#elif defined(__APPLE__)
  LimitMacRenderPath(render_limits_);
#endif
  cap_inputs.render_path = render_limits_;
  for (const std::string_view token : ShippedBackends()) {
    RendererProbe probe;
    probe.token = std::string(token);
    probe.built = true;
    probe.detected = true;
    probe.usable = true;
    // The backend a boot with no stored choice lands on. Named in the snapshot so the graphics
    // policy has a stable default; which backend a *loaded* plugin really initialised is reported
    // by the app (`active_renderer_`) and is P4's device-probe item, not this table's.
    probe.active = token == kFallbackBackend;
    // Empty: the title's native MSAA sample semantics have not been verified on this device, and an
    // unproved label must not ship (ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§7.1), so `native` is simply not offered.
    probe.native_aa_label.clear();
    probe.filtering_ceiling = kShippedFilteringCeiling;
    if (token == "vulkan") {
      const bool loader = VulkanLoaderIsUsable();
      probe.detected = loader;
      probe.usable = loader;
      probe.note = loader ? "not probed: a backend this project ships and has run"
                          : "the Vulkan loader (" +
                                std::string("Vulkan loader") +
                                ") is not present here";
    } else {
      probe.note = "not probed: a backend this project ships and has run";
    }
    cap_inputs.renderers.push_back(std::move(probe));
  }
  cap_inputs.revision = 1;
  capability_snapshot_ = BuildCapabilitySnapshot(cap_inputs);
  if (service_) {
    service_->SetReconciler(&reconciler_);
    const auto release = schema::CurrentReleaseSettings();
    const bool auto_orientation = schema::UsesWindowOrientation(release);
    const bool mobile_window_orientation = schema::UsesMobileWindowOrientation(release);
    const bool device_render_scale = schema::UsesDeviceRenderScale(release);
    const auto portrait_for = [&](SettingId id) {
      const auto geometry = platform::CurrentMobileWindowGeometry();
      return auto_orientation ? geometry.version && geometry.IsPortrait()
                               : service_->EffectiveValue(id).text == "portrait";
    };
    MobileRenderPresets mobile_presets;
#if defined(RB_BLITZ_XBOX_UWP)
    auto output = XboxHdmiDisplaySize();
    if (output.height <= 0) output = capability_snapshot_.primary_display_size;
    xbox_render_policy_ = XboxAdaptiveRenderPolicy(DetectXboxModel(), output,
                                                  cap_inputs.system_memory_mb);
#elif !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID)
    MobileRenderBudget budget;
    if (device_render_scale) {
      // The early service display basis is populated by SetCapabilities below.
      const bool preview = schema::CurrentReleaseSettings().mobile_preview;
      const auto native = preview ? MobilePreviewDisplayBasis(capability_snapshot_.primary_display_size)
                                  : capability_snapshot_.primary_display_size;
      mobile_presets = SelectMobileRenderPresets(native,
          portrait_for(SettingId::kInterfaceOrientation) && mobile_window_orientation,
          portrait_for(SettingId::kGameplayOrientation) && mobile_window_orientation,
          service_->RequestedValue(SettingId::kAntiAliasing).text == "native", budget);
      REXLOG_INFO("render: device assessment app={} MiB GPU={} MiB copy={} MiB/s thermal_limited={} "
                  "interface={} performance={} quality={}",
                  budget.app_headroom_bytes >> 20, budget.gpu_headroom_bytes >> 20,
                  budget.gpu_bytes_per_second >> 20, budget.thermal_limited,
                  mobile_presets.interface_tier, mobile_presets.performance_tier,
                  mobile_presets.quality_tier);
    }
#endif
    service_->SetCapabilities(capability_snapshot_);
    // Auto follows the current display on every boot, without running a benchmark.
#if defined(RB_BLITZ_IOS_IMPORTER)
    constexpr int kPolicyVersion = kIOSImporterPolicyVersion;
#elif defined(RB_BLITZ_IOS)
    constexpr int kPolicyVersion = kIOSPolicyVersion;
#elif defined(RB_BLITZ_XBOX_UWP)
    constexpr int kPolicyVersion = 6;
#else
    constexpr int kPolicyVersion = 4;
#endif
    const auto recommendation = RecommendGraphics(capability_snapshot_);
    GraphicsValues recommendations = {
        {SettingId::kRenderer, recommendation.renderer},
        {SettingId::kResolution, recommendation.resolution},
        {SettingId::kAspectRatio, [] { Value v; v.kind = ValueKind::kEnum; v.text = "auto"; return v; }()},
        {SettingId::kRenderScale, [] { Value v; v.kind = ValueKind::kEnum; v.text = "auto"; return v; }()},
        {SettingId::kAntiAliasing, recommendation.anti_aliasing},
        {SettingId::kFiltering, recommendation.filtering}};
#if !defined(_WIN32)
    // The graphics policy's conservative no-device fallback is Windows D3D12. A Vulkan-only
    // release must never write that fallback into settings.toml when a loader is missing.
    recommendations[SettingId::kRenderer].text = "vulkan";
#endif
    // Probe first, then persist both contexts before backend setup. Unknown
    // performance starts at 720 source pixels; native display size is no benchmark.
#if !defined(RB_BLITZ_XBOX_UWP)
    for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale}) {
      Value value;
      value.kind = ValueKind::kInt;
      const auto orientation_id = id == SettingId::kGameplayRenderScale
          ? SettingId::kGameplayOrientation : SettingId::kInterfaceOrientation;
      const bool portrait = mobile_window_orientation && portrait_for(orientation_id);
      value.integer = RecommendedDeviceRenderScale(service_->ResolutionProfileDisplay(), portrait,
          capability_snapshot_.verified_sustainable_resolution);
      recommendations[id] = value;
    }
#endif
    recommendations[SettingId::kMobileRenderScaleMode] =
        service_->DescriptorFor(SettingId::kMobileRenderScaleMode)->compiled_default;
    for (const auto id : {SettingId::kInterfaceResolution, SettingId::kGameplayResolution}) {
      Value value; value.kind = ValueKind::kEnum;
      value.text = device_render_scale
          ? RecommendedProfileResolution(service_->DescriptorFor(id)->choices,
                                         capability_snapshot_.verified_sustainable_resolution)
          : "native";
      recommendations[id] = value;
    }
    auto& store = service_->store();
    if (load_status_ == DocumentStatus::kOk || load_status_ == DocumentStatus::kMissing) {
      for (const auto id : store.document().migrated_graphics_preferences) {
        if (auto_orientation && schema::IsOrientationPreference(id)) continue;
        const auto& doc = store.document();
        const auto found = doc.values.find(id);
        if (found != doc.values.end())
          store.MarkChanged(id, found->second, doc.origins.contains(id) ? doc.origins.at(id) : Origin::kManual);
      }
      for (const auto& [id, value] : recommendations) {
        const auto& doc = store.document();
        const auto saved = doc.values.find(id);
        const bool refresh = doc.automatic_policy_version != kPolicyVersion;
        const bool desktop_ceiling = !device_render_scale &&
            (id == SettingId::kInterfaceResolution || id == SettingId::kGameplayResolution);
        if (saved == doc.values.end() ||
            ((refresh || desktop_ceiling) && doc.origins.contains(id) &&
             doc.origins.at(id) == Origin::kAutomatic && !ValueEquals(saved->second, value)))
          store.MarkChanged(id, value, Origin::kAutomatic);
      }
      const auto resolution = service_->RequestedValue(SettingId::kResolution);
      const auto compatible = ResolutionPreferenceForBoot(capability_snapshot_, resolution);
      if (!ValueEquals(resolution, compatible)) {
        store.MarkChanged(SettingId::kResolution, compatible, Origin::kAutomatic);
        diagnostics_.push_back("saved resolution is incompatible with this display; switched to Auto");
      }
#if defined(RB_BLITZ_IOS)
#if defined(RB_BLITZ_IOS_IMPORTER)
      if (ApplyIOSImportLaunchDefault(store, rb_blitz::platform::IOSImportUsesUltimate(),
                                      rb_blitz::platform::IOSImportCompletedSetup()))
        diagnostics_.push_back("iOS Game Version default follows the completed import");
#else
      if (UpgradeIOSLaunchDefault(store))
        diagnostics_.push_back("iOS default Game Version upgraded to bundled Ultimate");
#endif
#elif defined(RB_BLITZ_ANDROID)
      const auto& setup = rb_blitz::platform::AndroidAppPaths();
      const auto& initial = setup.initial_version;
      if ((setup.completed_setup || !store.document().values.contains(SettingId::kTarget)) &&
          (initial == "retail" || initial == "ultimate")) {
        Value target;
        target.kind = ValueKind::kEnum;
        target.text = initial == "ultimate" ? "ultimate" : "common";
        store.MarkChanged(SettingId::kTarget, target, Origin::kAutomatic);
      }
#elif defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
      if (!store.document().values.contains(SettingId::kTarget) &&
          InstalledUltimateSelected(executable_dir)) {
        Value target;
        target.kind = ValueKind::kEnum;
        target.text = "ultimate";
        store.MarkChanged(SettingId::kTarget, target, Origin::kAutomatic);
      }
#endif
      if (store.has_changes()) {
        store.MarkPolicyVersion(kPolicyVersion);
        const auto saved = store.Save();
        if (!saved.errors.empty()) diagnostics_.push_back(saved.errors.front());
      }
    }
    const auto render_mode = service_->EffectiveValue(SettingId::kMobileRenderScaleMode);
    if (device_render_scale) mobile_render_scale_mode_ = ParseMobileRenderScaleMode(render_mode.text);
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
    if (mobile_render_scale_mode_ == MobileRenderScaleMode::kInactive)
      mobile_render_scale_mode_ = MobileRenderScaleMode::kPerformance;
#endif
#if defined(RB_BLITZ_XBOX_UWP)
    // Reserve the multiplier for Quality so player-selected modes can change live.
    const int start = XboxModeHeight(mobile_render_scale_mode_);
    mobile_mode_ceiling_ = XboxMobileModeCeiling(xbox_render_policy_);
    mobile_presets = {start, start, start};
    REXLOG_INFO("render: Xbox startup={}p ceiling={}p capacity={}x expected memory={} MiB",
                mobile_presets.interface_tier, mobile_mode_ceiling_.interface_tier,
                mobile_mode_ceiling_.capacity, cap_inputs.system_memory_mb);
#elif defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
    const auto mobile_budget = CurrentMobileRenderBudget();
#if defined(RB_BLITZ_IOS)
    const auto capacity_budget = IOSMobileCapacityBudget(mobile_budget);
#else
    const auto& capacity_budget = mobile_budget;
#endif
    mobile_mode_ceiling_ = PlanMobileModeCeiling(service_->ResolutionProfileDisplay(),
        portrait_for(SettingId::kInterfaceOrientation),
        portrait_for(SettingId::kGameplayOrientation),
        service_->EffectiveValue(SettingId::kAntiAliasing).text == "native",
        capacity_budget, true);
    mobile_presets = {};
#if defined(RB_BLITZ_IOS)
    const auto display = service_->ResolutionProfileDisplay();
    const bool interface_portrait = portrait_for(SettingId::kInterfaceOrientation);
    const bool gameplay_portrait = portrait_for(SettingId::kGameplayOrientation);
    const bool native_msaa = service_->EffectiveValue(SettingId::kAntiAliasing).text == "native";
    mobile_presets.interface_tier = IOSStartupInterfaceTier(display, interface_portrait, gameplay_portrait, native_msaa,
        mobile_mode_ceiling_, mobile_budget, IsAdaptiveMobileMode(mobile_render_scale_mode_));
    mobile_presets.quality_tier = IOSStartupGameplayTier(display, interface_portrait, gameplay_portrait, native_msaa,
        mobile_mode_ceiling_, mobile_budget, mobile_presets.interface_tier, MobileRenderScaleMode::kQuality);
    mobile_presets.performance_tier = IOSStartupGameplayTier(display, interface_portrait, gameplay_portrait, native_msaa,
        mobile_mode_ceiling_, mobile_budget, mobile_presets.interface_tier, MobileRenderScaleMode::kPerformance);
#endif
    REXLOG_INFO("render: mobile ceiling interface={}p gameplay={}p capacity={}x",
                mobile_mode_ceiling_.interface_tier, mobile_mode_ceiling_.gameplay_tier,
                mobile_mode_ceiling_.capacity);
    REXLOG_INFO("render: mobile boot budget app={} MiB GPU={} MiB physical={} MiB thermal_limited={}",
                mobile_budget.app_headroom_bytes >> 20, mobile_budget.gpu_headroom_bytes >> 20,
                mobile_budget.physical_memory_bytes >> 20, mobile_budget.thermal_limited);
#endif
    if (MobileRenderScaleAutomatic()) {
      for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale}) {
        const bool gameplay = id == SettingId::kGameplayRenderScale;
        auto& tier = mobile_automatic_profiles_[id];
        tier.kind = ValueKind::kInt;
        tier.integer = !gameplay ? mobile_presets.interface_tier
            : mobile_render_scale_mode_ == MobileRenderScaleMode::kQuality
                ? mobile_presets.quality_tier : mobile_presets.performance_tier;
      }
      REXLOG_INFO("render: mobile {} preset interface={} gameplay={}", render_mode.text,
                  mobile_automatic_profiles_.at(SettingId::kInterfaceRenderScale).integer,
                  mobile_automatic_profiles_.at(SettingId::kGameplayRenderScale).integer);
    }
    // The legacy resolution value remains the internal pixel plan used
    // by the renderer/recovery journal. Only the two new preferences choose it.
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_XBOX_UWP)
    const auto aspect = service_->EffectiveValue(SettingId::kAspectRatio);
    const auto scale_value = service_->EffectiveValue(SettingId::kRenderScale);
#else
    const auto aspect = reconciler_.Reconcile(SettingId::kAspectRatio,
        *service_->DescriptorFor(SettingId::kAspectRatio),
        service_->RequestedValue(SettingId::kAspectRatio), capability_snapshot_).effective;
    const auto scale_request = service_->RequestedValue(SettingId::kRenderScale);
    const auto scale_value = reconciler_.Reconcile(SettingId::kRenderScale,
        *service_->DescriptorFor(SettingId::kRenderScale), scale_request, capability_snapshot_).effective;
#endif
    const auto orientation = portrait_for(SettingId::kInterfaceOrientation) ? "portrait" : "landscape";
    int32_t scale = scale_value.text.size() == 2 ? scale_value.text[0] - '0' : 1;
    auto plan = PlanRenderSettings(render_limits_, capability_snapshot_.primary_display_size,
                                  aspect.text, scale, orientation);
    if (!plan.supported) plan = PlanRenderSettings(render_limits_, capability_snapshot_.primary_display_size,
                                                   "auto", 1, orientation);
    if (plan.supported) {
      const bool mobile = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings());
      const auto profile_pixels = mobile
          ? service_->RenderScalePixels(SettingId::kInterfaceRenderScale,
                                    BootResolutionProfile(SettingId::kInterfaceRenderScale).integer)
          : ProfileResolution(service_->EffectiveValue(SettingId::kInterfaceResolution).text,
                              service_->ResolutionProfileDisplay());
      const auto gameplay_pixels = mobile
          ? service_->RenderScalePixels(SettingId::kGameplayRenderScale,
                                    BootResolutionProfile(SettingId::kGameplayRenderScale).integer)
          : ProfileResolution(service_->EffectiveValue(SettingId::kGameplayResolution).text,
                              service_->ResolutionProfileDisplay());
      // Reserve for the selected resolution ceilings on every platform.
      // Fixed low-resolution profiles need only their own capacity.
      profile_draw_scale_ = SelectedResolutionProfileDrawScale(profile_pixels, gameplay_pixels);
      profile_draw_scale_ = std::max(profile_draw_scale_, mobile_mode_ceiling_.capacity);
      const auto profile_plan = ProfileGuestFrame(profile_pixels, profile_draw_scale_);
      if (profile_plan.supported) plan = profile_plan;
      // Keep unsupported capacity visible to admission. Falling back with a
      // zero profile scale would silently redefine the saved native endpoint.
      Value pixels; pixels.kind = ValueKind::kResolution;
      pixels.width = plan.guest_size.width * plan.draw_scale;
      pixels.height = plan.guest_size.height * plan.draw_scale;
      service_->SetBootValues({{SettingId::kResolution, pixels}}, "settings.graphics.aspect_scale");
      REXLOG_INFO("settings_boot: aspect {} render scale {} -> {}x{} (recommended {}x)",
          aspect.text, scale_value.text, pixels.width, pixels.height,
          capability_snapshot_.recommended_render_scale);
    }
    std::string error;
    if (!graphics_boot_.Open(paths_.settings_file, &error, auto_orientation) && !error.empty())
      diagnostics_.push_back(error);
    // The journal keys on what the player chose (`wanted`), while the recovery target and the
    // self-recovery guard are judged against what this boot would really apply (`attempt`): a
    // resolution left on Auto and an explicit size it resolves to are the same pixels but not
    // the same request, and choosing one after the other must earn a fresh attempt (the owner's
    // installed-copy report, 2026-10-15).
    GraphicsValues wanted;
    GraphicsValues attempt;
    for (const SettingId id : {SettingId::kRenderer, SettingId::kResolution,
                               SettingId::kInterfaceResolution, SettingId::kGameplayResolution,
                               SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale,
                               SettingId::kForce16By9,
                               SettingId::kInterfaceOrientation, SettingId::kGameplayOrientation, SettingId::kAspectRatio, SettingId::kRenderScale,
                               SettingId::kAntiAliasing, SettingId::kFiltering}) {
      if (auto_orientation && schema::IsOrientationPreference(id)) continue;
      wanted[id] = service_->RequestedValue(id);
      attempt[id] = BootResolutionProfile(id);
    }
    if (MobileRenderScaleAutomatic()) {
      // Keys for automatic allocation failures exclude saved Manual choices.
      for (const auto& [id, value] : mobile_automatic_profiles_) {
        wanted[id] = value;
#if defined(RB_BLITZ_IOS)
        // A different live startup budget must not bypass a saved recovery.
        wanted[id].integer = 720;
#endif
      }
      wanted[SettingId::kMobileRenderScaleMode] = render_mode;
      attempt[SettingId::kMobileRenderScaleMode] = render_mode;
      mobile_automatic_recovery_request_ = wanted;
    }
    const auto fallback = RecoverGraphics(capability_snapshot_, attempt.at(SettingId::kResolution),
                                          attempt.at(SettingId::kRenderer).text, true);
    const GraphicsValues safe = {{SettingId::kRenderer, fallback.renderer},
                                 {SettingId::kResolution, fallback.resolution},
                                 {SettingId::kAntiAliasing, fallback.anti_aliasing},
                                 {SettingId::kFiltering, fallback.filtering}};
    const bool forced_safe = rb_blitz::settings::title::settings_safe_graphics.Get();
    auto safe_values = safe;
    Value safe_aspect; safe_aspect.kind = ValueKind::kEnum; safe_aspect.text = "16:9";
    Value safe_scale; safe_scale.kind = ValueKind::kEnum; safe_scale.text = "1x";
    Value safe_orientation; safe_orientation.kind = ValueKind::kEnum; safe_orientation.text = "landscape";
    if (!auto_orientation) {
      safe_values[SettingId::kInterfaceOrientation] = safe_orientation;
      safe_values[SettingId::kGameplayOrientation] = safe_orientation;
    }
    safe_values[SettingId::kAspectRatio] = safe_aspect;
    safe_values[SettingId::kRenderScale] = safe_scale;
    AddSafeResolutionProfiles(safe_values, service_->ResolutionProfileDisplay());
    if (MobileRenderScaleAutomatic()) safe_values[SettingId::kMobileRenderScaleMode] = render_mode;
    error.clear();
    const bool profile_journal_ready = resolution_profile_state_.Open(paths_.settings_file, &error, auto_orientation);
    if (!profile_journal_ready && !error.empty()) diagnostics_.push_back(error);
    const bool profile_failed = profile_journal_ready && resolution_profile_state_.Recover(wanted, &error);
    const bool profile_recovery = profile_failed || !profile_journal_ready || !error.empty();
    bool recover_automatic_profiles = false;
#if defined(RB_BLITZ_IOS)
    // Performance+ starts at 720p but can switch to adaptive rendering without
    // restarting. Keep the admitted capacity for that transition after recovery.
    recover_automatic_profiles = !forced_safe && MobileRenderScaleAutomatic();
    if (recover_automatic_profiles) {
      for (const auto& [id, value] : mobile_automatic_profiles_) safe_values[id] = value;
    }
#endif
    if (profile_failed)
      diagnostics_.push_back(recover_automatic_profiles
          ? "a render allocation was rejected; recalculating startup tiers for the selected mode"
          : "a render allocation was rejected; using the safe graphics profile");
    else if (profile_recovery)
      diagnostics_.push_back(recover_automatic_profiles
          ? "render profile recovery storage is unavailable; keeping the selected mode's startup tiers"
          : "render profile recovery storage is unavailable; using the safe graphics profile");
    if (profile_recovery && !forced_safe) {
      // A failed quality allocation does not require rotating or reshaping the
      // presentation. Keep the boot's layout while reducing both quality tiers.
      for (const auto id : {SettingId::kInterfaceOrientation, SettingId::kGameplayOrientation,
                            SettingId::kForce16By9, SettingId::kAspectRatio})
        if (const auto found = attempt.find(id); found != attempt.end()) safe_values[id] = found->second;
    }
    auto selected = graphics_boot_.Select(wanted, attempt, safe_values, forced_safe || profile_recovery);
    if (graphics_boot_.retrying()) {
      diagnostics_.push_back(
          "the saved graphics request failed to present before; this boot retries it once");
    }
    const bool startup_recovered = graphics_boot_.recovered();
    if (startup_recovered || forced_safe || profile_recovery) {
#if defined(RB_BLITZ_XBOX_UWP)
      if (!forced_safe && MobileRenderScaleAutomatic()) {
        error.clear();
        SelectXboxPerformancePlusRecovery(*service_, graphics_boot_, resolution_profile_state_,
                                         wanted, selected, &error);
        if (!error.empty()) diagnostics_.push_back(error);
        mobile_automatic_recovery_request_ = wanted;
        mobile_render_scale_mode_ = MobileRenderScaleMode::kPerformancePlus;
        diagnostics_.push_back("Xbox graphics recovery selected Performance+");
      }
#endif
      ApplyReleaseGraphicsRules(selected, schema::CurrentReleaseSettings());
      std::map<SettingId, Value> recovered_layout;
      for (const auto id : {SettingId::kForce16By9, SettingId::kInterfaceOrientation,
                            SettingId::kGameplayOrientation})
        if (const auto value = selected.find(id); value != selected.end())
          recovered_layout[id] = value->second;
      service_->SetBootValues(std::move(recovered_layout), "settings.graphics.recovered_from_failure");
      for (auto& [id, value] : selected) {
        if (id == SettingId::kInterfaceResolution || id == SettingId::kGameplayResolution)
          value.text = ReconcileProfileResolutionToken(value.text,
              service_->DescriptorFor(id)->choices);
        if (id != SettingId::kResolution)
          value = reconciler_.Reconcile(id, *service_->DescriptorFor(id), value, capability_snapshot_).effective;
      }
      // Internal pixel plans may exceed the display's old preset offer gate.
      // Rebuild them from recovered controls rather than clamping their shape.
      if (profile_draw_scale_) {
        const bool mobile = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings());
        const auto pixels = mobile
            ? service_->RenderScalePixels(SettingId::kInterfaceRenderScale,
                                      selected.at(SettingId::kInterfaceRenderScale).integer)
            : ProfileResolution(selected.at(SettingId::kInterfaceResolution).text,
                                service_->ResolutionProfileDisplay());
        const auto gameplay_pixels = mobile
            ? service_->RenderScalePixels(SettingId::kGameplayRenderScale,
                                      selected.at(SettingId::kGameplayRenderScale).integer)
            : ProfileResolution(selected.at(SettingId::kGameplayResolution).text,
                                service_->ResolutionProfileDisplay());
        profile_draw_scale_ = SelectedResolutionProfileDrawScale(pixels, gameplay_pixels);
#if defined(RB_BLITZ_XBOX_UWP)
        // Resolve backing follows the active frame. Keep the admitted multiplier
        // so the 720p recovery frame can switch to higher presets live.
        mobile_mode_ceiling_ = XboxRecoveryModeCeiling(
            mobile_mode_ceiling_, profile_draw_scale_, !forced_safe && MobileRenderScaleAutomatic());
        profile_draw_scale_ = mobile_mode_ceiling_.capacity;
#elif defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
        if (recover_automatic_profiles)
          profile_draw_scale_ = std::max(profile_draw_scale_, mobile_mode_ceiling_.capacity);
        else
          mobile_mode_ceiling_ = {720, 720, profile_draw_scale_};
#endif
        const auto recovered = ProfileGuestFrame(pixels, profile_draw_scale_);
        if (recovered.supported) {
          auto& value = selected[SettingId::kResolution];
          value.kind = ValueKind::kResolution;
          value.width = recovered.guest_size.width * recovered.draw_scale;
          value.height = recovered.guest_size.height * recovered.draw_scale;
        }
      } else if (selected.contains(SettingId::kAspectRatio) && selected.contains(SettingId::kRenderScale)) {
        const auto token = selected.at(SettingId::kRenderScale).text;
        const int recovered_scale = token.size() == 2 ? token[0] - '0' : 1;
        const auto recovered = PlanRenderSettings(render_limits_, capability_snapshot_.primary_display_size,
            selected.at(SettingId::kAspectRatio).text, recovered_scale,
            selected.contains(SettingId::kInterfaceOrientation) ? selected.at(SettingId::kInterfaceOrientation).text : "landscape");
        if (recovered.supported) {
          auto& pixels = selected[SettingId::kResolution];
          pixels.kind = ValueKind::kResolution;
          pixels.width = recovered.guest_size.width * recovered.draw_scale;
          pixels.height = recovered.guest_size.height * recovered.draw_scale;
        }
      }
      if (!forced_safe && (profile_failed || (startup_recovered && !profile_recovery))) {
        for (const auto id : {SettingId::kResolution, SettingId::kInterfaceResolution,
                              SettingId::kGameplayResolution, SettingId::kInterfaceRenderScale,
                              SettingId::kGameplayRenderScale, SettingId::kMobileRenderScaleMode,
                              SettingId::kRenderScale,
                              SettingId::kAntiAliasing, SettingId::kFiltering}) {
          const auto row = selected.find(id);
          const auto original = attempt.find(id);
          if (row != selected.end() && original != attempt.end() && !ValueEquals(row->second, original->second)) {
            graphics_recovered_ = true;
            break;
          }
        }
      }
      for (auto& [id, value] : mobile_automatic_profiles_) {
        value = selected.at(id);
        selected.erase(id);
      }
      if (MobileRenderScaleAutomatic()) selected.erase(SettingId::kMobileRenderScaleMode);
      service_->SetBootValues(std::move(selected), "settings.graphics.recovered_from_failure");
      diagnostics_.push_back("safe graphics selected");
    }
  }

  // A display preview can end in a crash before Keep/Revert. Its marker names the last working
  // choice; use that choice for this boot without rewriting the saved preference. Clear the marker
  // only after the same presented-frame probe that protects graphics recovery succeeds.
  display_preview_recovery_pending_ = false;
  if (service_ && !paths_.settings_file.empty()) {
    std::string previous;
    bool pending = false;
    std::string error;
    if (!ReadUnconfirmedDisplayPreview(paths_.settings_file, &previous, &pending, &error)) {
      diagnostics_.push_back("display preview recovery marker could not be read: " + error);
    } else if (pending) {
      Value recovered_display;
      recovered_display.kind = ValueKind::kEnum;
      recovered_display.text = previous;
      service_->SetBootValues({{SettingId::kDisplay, std::move(recovered_display)}},
                              "settings.display.recovered_unconfirmed_preview");
      display_preview_recovery_pending_ = true;
      diagnostics_.push_back("unconfirmed display preview: using the previous window mode until "
                             "a menu frame presents");
    }
  }

  // --- the path roots -----------------------------------------------------------------------
  // paths.toml is the installer's file and the user may hand-edit it; its values replace the legacy
  // profile's path fields (ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§9.1) and are written at the config rank so the game's own rb_blitz.toml
  // still outranks them. An explicit environment/CLI value outranks both and is left alone.
  PathRoots roots;
  const auto portable_data = platform::DesktopPortableData(rex::platform::GetExecutableFolder());
  const auto configured_dlc = ResolvePathValue(path_file_.paths.dlc_root, paths_.paths_file, {});
  if (!configured_dlc.empty() &&
      (portable_data.empty() || !fs::IsSameOrInside(configured_dlc, portable_data / "game"))) {
    roots.dlc_root = portable_data.empty() ? PathText(configured_dlc) : configured_dlc.string();
    if (ExplicitlyOwned("dlc_root", SettingId::kUnknown)) {
      diagnostics_.push_back(
          "dlc_root is set by an explicit source; the path file's value was not applied");
    } else {
      roots.have_dlc_root = WriteCvar("dlc_root", roots.dlc_root, SettingId::kUnknown);
    }
  }
  if (!path_file_.paths.user_data_root.empty()) {
    const auto configured = ResolvePathValue(path_file_.paths.user_data_root, paths_.paths_file, {});
    roots.user_data_root = portable_data.empty() ? PathText(configured) : configured.string();
    if (ExplicitlyOwned("user_data_root", SettingId::kUnknown)) {
      diagnostics_.push_back(
          "user_data_root is set by an explicit source; the path file's value was not applied");
    } else {
      roots.have_user_data_root =
          WriteCvar("user_data_root", roots.user_data_root, SettingId::kUnknown);
    }
  }
#if !defined(_WIN32)
  else if (const auto native_data = NativeUserRootsFromEnvironment().data;
           portable_data.empty() && !native_data.empty() &&
           !ExplicitlyOwned("user_data_root", SettingId::kUnknown)) {
    // Native packages are read-only. Keep saves under the user's data root when
    // paths.toml does not explicitly select another location.
    roots.user_data_root = PathText(native_data);
    roots.have_user_data_root =
        WriteCvar("user_data_root", roots.user_data_root, SettingId::kUnknown);
  }
#endif

  // Language also defaults to Auto if no writable profile is available.
  const auto language = service_ ? service_->EffectiveValue(SettingId::kLanguage).text : "auto";
  ApplyCvars({{"kernel.user_language", std::to_string(localization::LanguageId(language))}},
             SettingId::kLanguage, /*defer_unregistered=*/false);

  // --- the rows, at the config rank ---------------------------------------------------------
  if (service_) {
    const Value target_value = service_->EffectiveValue(SettingId::kTarget);
    const std::optional<profile::LaunchTarget> target =
        profile::ParseLaunchTarget(target_value.text);
    const LicensePolicy policy{kPurchasedLicenseMask, kTrialLicenseMask};
    ApplyCvars(TargetToCvars(target.value_or(profile::LaunchTarget::kCommon), policy),
               SettingId::kTarget, /*defer_unregistered=*/false);

    // The renderer first (OnPreSetup reads it when it loads the plugin), then the rows the mod's own
    // hooks read when they configure, then the graphics rows whose cvars belong to the *GPU plugin*:
    // `vsync`, `native_2x_msaa`, `swap_post_effect` and `anisotropic_override` are defined in
    // the Xenos backend module and do not exist until it is loaded, so those writes are collected here and
    // made in AfterLoadXexImage - where the fact that they could not be written at the config rank
    // is reported rather than swallowed.
    for (const SettingId id :
         {SettingId::kRenderer, SettingId::kRefreshMusicLibrary,
          SettingId::kDlcScanThreads, SettingId::kDlcMenuSongs,
          SettingId::kLoadGuard, SettingId::kStartup,
          SettingId::kHiddenSongsInSearch, SettingId::kAutoHideFailedSongs,
          SettingId::kGroupSongVersions,
          SettingId::kHideOfflinePrompts, SettingId::kScrollbarShortcuts,
          SettingId::kHideMainMenu, SettingId::kHiddenMainMenu, SettingId::kVsync,
          SettingId::kFpsLimit, SettingId::kFpsCounter,
          SettingId::kFiltering, SettingId::kResolution, SettingId::kAntiAliasing,
          SettingId::kDisplay, SettingId::kSettingsLabels, SettingId::kSettingsLabelSize, SettingId::kHideAchievements,
          SettingId::kUnlockPowerups, SettingId::kAchievementSize,
          SettingId::kBackgroundMusicNavigation, SettingId::kMusicPlayer, SettingId::kTouchButtons, SettingId::kTouchMotionDeploy,
          SettingId::kTouchLaneSwipe, SettingId::kHideExitGame}) {
      ApplyRow(id, /*defer_unregistered=*/true);
    }
  }
  return roots;
}

void SettingsBoot::ApplyRow(const SettingId id, const bool defer_unregistered) {
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  if (id == SettingId::kVsync) return;
#endif
  if (!service_) {
    return;
  }
  const Descriptor* descriptor = service_->DescriptorFor(id);
  if (descriptor == nullptr) {
    return;
  }
  const Value value = service_->EffectiveValue(id);
  // A row nobody has chosen keeps the game's own default: the compiled default is not a preference
  // and writing it would turn "never chosen" into "chosen" (which is exactly what the hidden-menu
  // list must not do - an empty selection hides nothing, an absent one keeps the defaults).
  if (service_->EffectiveSource(id) == Source::kCompiledDefault) {
    return;
  }
  if (service_->IsOverridden(id)) {
    overrides_[id] = service_->EffectiveSource(id);
    override_values_[id] = value;
    return;
  }

  switch (id) {
    case SettingId::kRenderer: {
      if (value.text.empty()) {
        return;
      }
      ApplyCvars({{"gpu_backend", value.text}}, id, defer_unregistered);
      return;
    }
    case SettingId::kVsync: {
      ApplyCvars({{"vsync", BoolText(value.boolean)}}, id, defer_unregistered);
      return;
    }
    case SettingId::kAntiAliasing: {
      ApplyCvars(AntiAliasingToCvars(value.text), id, defer_unregistered);
      return;
    }
    case SettingId::kFiltering: {
      int32_t cvar_value = 0;
      if (!FilteringToCvarValue(value.text, &cvar_value)) {
        return;
      }
      ApplyCvars({{"anisotropic_override", std::to_string(cvar_value)}}, id, defer_unregistered);
      return;
    }
    case SettingId::kDisplay: {
      // Two cvars, one row: the window mode is not one SDK flag. An empty assignment set (a token
      // this build does not know) is reported instead of guessed at.
      const auto assignments = DisplayToCvars(value.text);
      if (assignments.empty()) {
        REXLOG_WARN("settings_boot: '{}' is not a window mode this build knows; the row was not "
                    "applied", value.text);
        return;
      }
      ApplyCvars(assignments, id, defer_unregistered);
      return;
    }
    case SettingId::kResolution: {
      screen_plan_ = profile_draw_scale_ ? ProfileGuestFrame({value.width, value.height}, profile_draw_scale_)
                                         : PlanGuestScreen(render_limits_, {value.width, value.height});
      if (screen_plan_.supported) {
        ApplyCvars({{"gpu.resolution_scale_x", std::to_string(screen_plan_.draw_scale)},
                    {"gpu.resolution_scale_y", std::to_string(screen_plan_.draw_scale)}}, id,
                   defer_unregistered);
      }
      return;
    }
    case SettingId::kTarget:
      return;  // handled as a group, above, because it writes two cvars
    default:
      break;
  }

  const std::string_view cvar = CvarForSetting(id);
  if (cvar.empty()) {
    return;  // provider-owned or an action: nothing of ours to write
  }
  std::string text;
  switch (value.kind) {
    case ValueKind::kBool:
      text = BoolText(value.boolean);
      break;
    case ValueKind::kInt:
      text = std::to_string(value.integer);
      break;
    case ValueKind::kEnum:
    case ValueKind::kString:
      text = value.text;
      break;
    case ValueKind::kList:
      // An *explicitly empty* list is a real selection ("hide nothing") and is written as such; the
      // "never chosen" case is the kNone kind, which never reaches here.
      text = ListText(value.list);
      break;
    default:
      return;
  }
  ApplyCvars({{std::string(cvar), std::move(text)}}, id, defer_unregistered);
}

void SettingsBoot::ApplyCvars(const std::vector<CvarAssignment>& assignments, const SettingId id,
                              const bool defer_unregistered) {
  // Compound settings are atomic with respect to explicit overrides (target/license and AA).
  bool overridden = false;
  for (const auto& [name, value] : assignments) {
    overridden = ExplicitlyOwned(name, id) || overridden;
  }
  if (overridden) {
    return;
  }
  for (const auto& [name, value] : assignments) {
    if (ExplicitlyOwned(name, id)) {
      diagnostics_.push_back(name + " is set by an explicit source; the stored row was not applied");
      continue;
    }
    if (WriteCvar(name, value, id)) {
      continue;
    }
    if (defer_unregistered) {
      // The cvar does not exist yet (the GPU plugin's do not, until it is loaded). Remembered with
      // its row, so the write that finally happens is verified like every other one.
      deferred_writes_.push_back(Applied{id, name, value, false});
    } else {
      REXLOG_WARN("settings_boot: the registry does not know '{}'; its row cannot be applied", name);
    }
  }
}

bool SettingsBoot::WriteCvar(const std::string& name, const std::string& value, const SettingId id) {
  const auto result=WriteRuntimeSetting(name,value,rex::SettingLayer::kTitle);
  if (!result.accepted()) return false;
  // Late GPU owners replay queued title values when they register. Keep their
  // ownership record too; FinishInit verifies the active value after replay.
  if (id != SettingId::kUnknown) {
    applied_.push_back(Applied{id, name, value, false});
  }
  return true;
}

// ------------------------------------------------------------------------------------------------
// P2: the window and the presenter follow the render size
// ------------------------------------------------------------------------------------------------

bool SettingsBoot::WriteWindowCvar(const std::string& name, const std::string& value) {
  if (name.empty()) {
    return false;
  }
  // This runs *after* the game's own rb_blitz.toml (loaded right after OnConfigurePaths) and at the
  // same rank, so a plain config write would beat the file a developer put the value in. A cvar
  // somebody else already named - the file, the environment or the command line - is therefore left
  // completely alone: the window policy is a default for a boot nobody configured, not an override
  // (contracts ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§4.2).
  if (InspectRuntimeSetting(name).staged_source != rex::SettingLayer::kDefault) {
    REXLOG_INFO("settings_boot: '{}' is explicitly configured ('{}'); the window policy left it "
                "alone", name, InspectRuntimeSetting(name).active_value);
    return false;
  }
  if (!WriteRuntimeSetting(name, value, rex::SettingLayer::kTitle).accepted()) {
    REXLOG_WARN("settings_boot: the registry does not know '{}'; the window policy could not set "
                "it", name);
    return false;
  }
  // `SetFlagFromConfig` reports success for a skipped write as well as an applied one, so the value
  // is read back - the same rule FinishInit applies to the stored rows.
  if (const std::string actual = InspectRuntimeSetting(name).active_value; actual != value) {
    REXLOG_WARN("settings_boot: '{}' = '{}' did not stand (the effective value is '{}')", name,
                value, actual);
    return false;
  }
  // Named on the way out: the boot's own evidence that the window really was given this size and
  // this handle policy, rather than a line whose absence has to be read as success.
  REXLOG_INFO("settings_boot: window policy: {} = {}", name, value);
  return true;
}

void SettingsBoot::SeedStoreSettings() {
  // The workers of the RhythmVerse store never read the settings store or a cvar registry: they read
  // an immutable snapshot (src/store/store_settings.h). The hot applier keeps it current while the
  // game runs; this is the other half - a value the player committed in an earlier session reaches
  // the snapshot before anything can ask for a catalogue page.
  if (!service_) {
    REXLOG_INFO("settings_boot: no settings store; the RhythmVerse snapshot stays at its defaults");
    return;
  }
  store::StoreSettings settings;
  settings.enabled = service_->EffectiveValue(SettingId::kRhythmVerse).boolean;
  settings.instruments.guitar = service_->EffectiveValue(SettingId::kRhythmVerseGuitar).boolean;
  settings.instruments.bass = service_->EffectiveValue(SettingId::kRhythmVerseBass).boolean;
  settings.instruments.drums = service_->EffectiveValue(SettingId::kRhythmVerseDrums).boolean;
  settings.instruments.vocals = service_->EffectiveValue(SettingId::kRhythmVerseVocals).boolean;
  settings.instruments.keys = service_->EffectiveValue(SettingId::kRhythmVerseKeys).boolean;
  const std::uint64_t generation = store::PublishSettings(settings);
  REXLOG_INFO(
      "settings_boot: RhythmVerse {}; filter guitar={} bass={} drums={} vocals={} keys={} "
      "(store settings snapshot generation {})",
      settings.enabled ? "on" : "off", settings.instruments.guitar ? "on" : "off",
      settings.instruments.bass ? "on" : "off", settings.instruments.drums ? "on" : "off",
      settings.instruments.vocals ? "on" : "off", settings.instruments.keys ? "on" : "off",
      generation);
}

void SettingsBoot::ApplyWindowPolicy() {
  // The render size this run really produces: the planner's guest size times its draw scale is the
  // request back again, exactly (`PlanGuestScreen` is RenderPathSizes' inverse). With no plan the
  // title renders its own 1280x720, and nothing about the window should move.
  if (!screen_plan_.supported) {
    REXLOG_INFO("settings_boot: no render plan this boot; the window keeps the title's own size");
    return;
  }
  DisplayMode source{screen_plan_.guest_size.width * screen_plan_.draw_scale,
                     screen_plan_.guest_size.height * screen_plan_.draw_scale};
  const auto release = schema::CurrentReleaseSettings();
  const bool native_portrait = !schema::UsesDeviceRenderScale(release) &&
      capability_snapshot_.primary_display_size.width > 0 &&
      capability_snapshot_.primary_display_size.width < capability_snapshot_.primary_display_size.height;
  const bool portrait = BootPortraitWidth() != 0 || release.mobile_preview || native_portrait;
  // Render profiles only change the picture inside the window. Seed the
  // startup window independently of the quality tier, keeping the selected
  // portrait aspect instead of cropping the physical monitor's aspect.
  if (profile_draw_scale_ && capability_snapshot_.primary_display_size.width > 0 &&
      capability_snapshot_.primary_display_size.height > 0) {
    source = ProfileWindowSource(capability_snapshot_.primary_display_size,
        service_ ? service_->ResolutionProfileDisplay() : capability_snapshot_.primary_display_size,
        portrait);
  }
  // The presenter derives the shape of its output region from the *video mode* aspect, not from the
  // frame's (docs/settings/graphics.md part 1 ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§3), so a size the title would not have chosen has to
  // be reported there or the correct frame is squashed into a 16:9-shaped region. The title itself
  // never reads the video mode (part 1 ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§4); the presenter and the startup window's own default size
  // are what do.
  DisplayMode presentation = source;
#if defined(RB_BLITZ_IOS)
  // Guest widths are aligned to 16 pixels. Use the display's exact aspect
  // for presentation so rounding that width cannot introduce tiny side bars.
  if (!portrait && capability_snapshot_.primary_display_size.width > 0 &&
      capability_snapshot_.primary_display_size.height > 0) {
    presentation = capability_snapshot_.primary_display_size;
    if (presentation.width < presentation.height) std::swap(presentation.width, presentation.height);
  }
#endif

  // The video mode describes the aspect, independently of the render allocation.
  // Portrait targets can be narrower than the SDK's 640-pixel video-mode floor.
  presentation = PresentationVideoMode(presentation);
  WriteWindowCvar("video_mode_width", std::to_string(presentation.width));
  WriteWindowCvar("video_mode_height", std::to_string(presentation.height));

#if defined(RB_BLITZ_XBOX_UWP)
  const auto hdmi = XboxHdmiDisplaySize();
  if (!title::settings_safe_graphics.Get() && service_ && !graphics_recovered_) {
    // The Guide can reset D3D12 with a 1440p CoreWindow on Series S.
    // Keep its native 1080p surface and supersample Quality into it.
    const auto backing = DetectXboxModel() == XboxModel::kSeriesS
        ? DisplayMode{} : XboxSwapChainSize(hdmi, mobile_mode_ceiling_.interface_tier);
    if (backing.height) {
      WriteWindowCvar("window_width", std::to_string(backing.width));
      WriteWindowCvar("window_height", std::to_string(backing.height));
    }
  }
  REXLOG_INFO("render: Xbox HDMI {}x{}; CoreWindow {}x{}", hdmi.width, hdmi.height,
              capability_snapshot_.primary_display_size.width,
              capability_snapshot_.primary_display_size.height);
#else
  const DisplayMode render = native_portrait ? capability_snapshot_.primary_display_size :
      portrait ? PortraitCropSize(source) : source;
  // Fit the backing-pixel client into the usable desktop. The SDK converts once
  // to native window units. Explicit window settings retain their rank.
  const long monitor_index =
      std::strtol(InspectRuntimeSetting("monitor").active_value.c_str(), nullptr, 10);
  const DesktopMetrics desktop = ProbeDesktop(static_cast<int32_t>(monitor_index));
  const ClientFit fit = FitClientToDesktop(render, desktop);
  const double aspect = double(render.width) / double(render.height);
  if (!desktop.available) {
    if (portrait) {
      WriteWindowCvar("window_width", std::to_string(render.width));
      WriteWindowCvar("window_height", std::to_string(render.height));
    }
    REXLOG_INFO("settings_boot: window {}x{} (aspect {:.4f}); no usable desktop measurement, so it "
                "is created at the render size", render.width, render.height, aspect);
  } else if (!fit.shrunk && !portrait) {
    // The video mode already gives exactly this size, so nothing is written. If somebody named the
    // window's size instead, it is theirs and the line says so rather than implying this policy
    // chose it.
    const bool window_named =
        InspectRuntimeSetting("window_width").staged_source != rex::SettingLayer::kDefault ||
        InspectRuntimeSetting("window_height").staged_source != rex::SettingLayer::kDefault;
    REXLOG_INFO("settings_boot: window {}x{} (aspect {:.4f}) fits the usable desktop {}x{} with "
                "{}+{} px of decorations{}",
                render.width, render.height, aspect, desktop.work_area.width,
                desktop.work_area.height, desktop.frame_extent.width, desktop.frame_extent.height,
                window_named ? "; the window size is explicitly configured" : "");
  } else {
    const DisplayMode logical = fit.client;
    // Both halves, attempted even if the first is refused: the two are one size, and a half-applied
    // pair would be worse than either outcome. The line below reports what happened, not what was
    // wanted - a boot whose window size is explicitly configured keeps its own size and says so.
    const bool wrote_width = WriteWindowCvar("window_width", std::to_string(logical.width));
    const bool wrote_height = WriteWindowCvar("window_height", std::to_string(logical.height));
    if (wrote_width && wrote_height) {
      REXLOG_INFO(
          "settings_boot: window {}x{} -> client {}x{} physical ({}x{} window coordinates at {}%), aspect "
          "{:.4f} kept, inside the usable desktop {}x{} minus {}x{} of decorations",
          render.width, render.height, fit.client.width, fit.client.height, logical.width,
          logical.height, desktop.scale_percent, aspect, desktop.work_area.width,
          desktop.work_area.height, desktop.frame_extent.width, desktop.frame_extent.height);
    } else {
      REXLOG_WARN("settings_boot: a {}x{} render wants a {}x{} client here, but this boot's window "
                  "size is explicitly configured; the fit was not applied and the window may not "
                  "match the picture's shape",
                  render.width, render.height, fit.client.width, fit.client.height);
    }
  }

  // The presenter preserves the frame's aspect inside a freely resizable client area.
  const auto resize_source = InspectRuntimeSetting("window_resizable").staged_source;
  if (resize_source <= rex::SettingLayer::kFile)
    WriteRuntimeSetting("window_resizable", "true", rex::SettingLayer::kRuntime);
  // The aspect the window shows and the aspect the render size has must be the same, or the
  // presenter letterboxes what it was handed. Stated rather than assumed, so a mismatch is a log
  // line and not a screenshot somebody has to interpret.
  if (desktop.available && fit.shrunk && !SameAspect(fit.client, render)) {
    REXLOG_WARN("settings_boot: the fitted window {}x{} is not the render size's aspect {:.4f}",
                fit.client.width, fit.client.height, aspect);
  }
#endif
}

bool SettingsBoot::ExplicitlyOwned(const std::string& name, const SettingId id) {
  const rex::SettingLayer source = InspectRuntimeSetting(name).staged_source;
  if (!HigherRank(source)) {
    return false;
  }
  if (id != SettingId::kUnknown && service_) {
    overrides_[id] = OverrideSourceFor(source);
    const Descriptor* descriptor = service_->DescriptorFor(id);
    Value parsed;
    if (descriptor != nullptr &&
        schema::ParseTokenToValue(*descriptor, InspectRuntimeSetting(name).active_value, &parsed)) {
      override_values_[id] = parsed;
    }
  }
  return true;
}

// ------------------------------------------------------------------------------------------------
// 2. OnPostInitLogging
// ------------------------------------------------------------------------------------------------

void SettingsBoot::LogConfigured() const {
  for (const std::string& line : diagnostics_) {
    REXLOG_WARN("settings_boot: {}", line);
  }
  REXLOG_INFO("settings_boot: settings '{}' ({})", paths_.settings_file.string(),
              load_status_ == DocumentStatus::kOk        ? "loaded"
              : load_status_ == DocumentStatus::kMissing ? "absent; the compiled defaults apply"
              : load_status_ == DocumentStatus::kMalformed ? "malformed; left untouched"
                                                           : "unsupported version; left untouched");
  REXLOG_INFO("settings_boot: paths '{}' ({}), {} row(s) from the store, revision {}",
              paths_.paths_file.string(),
              path_file_.status == PathFileResult::Status::kOk         ? "read"
              : path_file_.status == PathFileResult::Status::kMissing  ? "absent"
                                                                       : "malformed; ignored",
              service_ ? service_->descriptors().size() : 0,
              service_ ? service_->revision() : 0);
  // The two identities a "my settings did not save" report needs, and which the two lines above do
  // not carry: the directory every write lands in, and the profile that chose it. The failure itself
  // names the OS reason (fs::OsErrorText), so a log then holds both halves of P3/D5's evidence.
  REXLOG_INFO("settings_boot: writes land in '{}'; profile '{}'",
              paths_.settings_file.parent_path().string(), paths_.legacy_profile.string());
  if (migration_.status != MigrationStatus::kNoLegacy) {
    REXLOG_INFO("settings_boot: migration {} - {} row(s) imported, {} translated, {} carried "
                "over, {} reported",
                MigrationName(migration_.status), migration_.stats.imported,
                migration_.stats.translated, migration_.stats.preserved,
                migration_.diagnostics.size());
    for (const std::string& line : migration_.diagnostics) {
      REXLOG_INFO("settings_boot:   {}", line);
    }
  }
  if (!migration_.backup.empty()) {
    REXLOG_INFO("settings_boot: the legacy profile was backed up to '{}'",
                migration_.backup.string());
  }
  REXLOG_INFO("settings_boot: {} row(s) applied at the config rank before the game's own config; "
              "rb_blitz.toml and any explicit source still outrank them",
              applied_.size());
  for (const Applied& row : applied_) {
    REXLOG_INFO("settings_boot:   {} = {}", row.cvar, row.expected);
  }
  if (!deferred_writes_.empty()) {
    REXLOG_INFO("settings_boot: {} cvar(s) belong to the GPU plugin and are written once it has "
                "registered them",
                deferred_writes_.size());
  }
  REXLOG_INFO("settings_boot: display {}x{}, {} exact render sizes; graphics preferences will be "
              "applied before presentation and render resources are initialized",
              capability_snapshot_.primary_display_size.width,
              capability_snapshot_.primary_display_size.height,
              capability_snapshot_.supported_resolutions.size());
}

bool SettingsBoot::BeforeGraphicsSetup(const std::string& active_renderer) {
  if (graphics_recovered_ || title::song_load_recovered.Get()) {
    // This launch uses the short route; the saved startup preference is retained.
    WriteRuntimeSetting("blitz.runtime.startup_mode", "fast", rex::SettingLayer::kRuntime).accepted();
    REXLOG_INFO("settings_boot: recovery uses fast startup for this launch");
  }
  active_renderer_ = active_renderer.empty() || active_renderer == "any"
                         ? kFallbackBackend : active_renderer;
  // Plugin flags now contain the developer config, environment and CLI values replayed at
  // registration. Even a config-rank value here outranks our earlier stored preference.
  for (const Applied& deferred : deferred_writes_) {
    const auto source = InspectRuntimeSetting(deferred.cvar).staged_source;
    if (source > rex::SettingLayer::kTitle) {
      overrides_[deferred.id] = OverrideSourceFor(source);
    }
  }
  for (const Applied& deferred : deferred_writes_) {
    if (overrides_.contains(deferred.id)) {
      REXLOG_INFO("settings_boot: {} is explicitly configured; stored preference skipped",
                  deferred.cvar);
      continue;
    }
    if (WriteCvar(deferred.cvar, deferred.expected, deferred.id)) {
      REXLOG_INFO("settings_boot: {} = {} (before graphics setup)", deferred.cvar,
                  deferred.expected);
    } else {
      REXLOG_WARN("settings_boot: could not apply {} before graphics setup", deferred.cvar);
    }
  }
  deferred_writes_.clear();

#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  // The guest FPS Limit is the mobile pacing control for all three modes.
  WriteRuntimeSetting("vsync", "false", rex::SettingLayer::kTitle);
#endif

  if (rb_blitz::settings::title::settings_safe_graphics.Get()) {
    const auto safe_draw_scale = std::to_string(profile_draw_scale_ ? profile_draw_scale_ : 1);
    for (const auto& [name, value] : std::map<std::string, std::string>{
        {"gpu.resolution_scale_x", safe_draw_scale}, {"gpu.resolution_scale_y", safe_draw_scale}, {"native_2x_msaa", "false"},
        {"swap_post_effect", "none"}, {"anisotropic_override", "-1"}})
      WriteRuntimeSetting(name, value, rex::SettingLayer::kRuntime);
#if defined(RB_BLITZ_IOS)
    screen_plan_ = PlanRenderSettings(render_limits_, capability_snapshot_.primary_display_size, "auto", 1);
#else
    screen_plan_ = PlanGuestScreen(render_limits_, {1280, 720});
#endif
    if (profile_draw_scale_ && service_) {
      const auto pixels = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings())
          ? service_->RenderScalePixels(SettingId::kInterfaceRenderScale,
                                    BootResolutionProfile(SettingId::kInterfaceRenderScale).integer)
          : ProfileResolution(service_->EffectiveValue(SettingId::kInterfaceResolution).text,
                              service_->ResolutionProfileDisplay());
      screen_plan_ = ProfileGuestFrame(pixels, profile_draw_scale_);
    }
    overrides_.erase(SettingId::kResolution);
    if (service_) {
      auto safe = RecoverGraphics(capability_snapshot_, service_->RequestedValue(SettingId::kResolution),
                                  kFallbackBackend, true);
#if defined(RB_BLITZ_IOS)
      if (screen_plan_.supported) {
        safe.resolution.kind = ValueKind::kResolution;
        safe.resolution.width = screen_plan_.guest_size.width;
        safe.resolution.height = screen_plan_.guest_size.height;
      }
#endif
      if (profile_draw_scale_ && screen_plan_.supported) {
        safe.resolution.kind = ValueKind::kResolution;
        safe.resolution.width = screen_plan_.guest_size.width * screen_plan_.draw_scale;
        safe.resolution.height = screen_plan_.guest_size.height * screen_plan_.draw_scale;
      }
      service_->SetBootValues({{SettingId::kResolution, safe.resolution}, {SettingId::kRenderer, safe.renderer},
          {SettingId::kAntiAliasing, safe.anti_aliasing}, {SettingId::kFiltering, safe.filtering}},
          "settings.graphics.safe_mode");
    }
  }
  // One-process render probe for windowed acceptance on a smaller physical display.
  // It bypasses only the display's offer gate, never the production render planner,
  // and does not change the settings service, visible choices or saved profile.
  if (const char* raw = std::getenv("RBBLITZ_PROBE_RENDER_SIZE"); raw != nullptr && *raw != '\0') {
    DisplayMode requested;
    if (rb_blitz::settings::title::settings_safe_graphics.Get() || overrides_.contains(SettingId::kResolution)) {
      REXLOG_WARN("settings_boot: render probe '{}' skipped: safe graphics or an explicit "
                  "resolution-scale override is active", raw);
    } else if (!ParseDisplayModeToken(std::string_view(raw), &requested)) {
      REXLOG_WARN("settings_boot: render probe '{}' skipped: expected one WxH token", raw);
    } else if (const GuestScreenPlan probe = PlanGuestScreen(DiagnosticTitleRenderPath(), requested);
               !probe.supported) {
      REXLOG_WARN("settings_boot: render probe {} skipped: outside the diagnostic planner's "
                  "bounds", raw);
    } else if (!WriteUniformScale(probe.draw_scale, rex::SettingLayer::kRuntime)) {
      REXLOG_WARN("settings_boot: render probe {} skipped: draw scale could not be applied", raw);
    } else {
      screen_plan_ = probe;
      probe_render_active_ = true;
      REXLOG_WARN("settings_boot: diagnostic render probe {} -> guest {}x{} at {}x; "
                  "saved resolution and menu choices unchanged", raw,
                  probe.guest_size.width, probe.guest_size.height, probe.draw_scale);
    }
  }
  if (screen_plan_.supported && overrides_.contains(SettingId::kResolution)) {
    // An explicit draw scale changes pixel density, not the selected aspect.
    // Keep guest geometry and presentation in agreement even for diagnostic flags.
    int64_t scale = 1;
    if (const auto uniform=UniformResolutionScale()) scale=*uniform;
    else REXLOG_WARN("settings_boot: unequal draw scale axes cannot be represented as one render scale");
    screen_plan_.draw_scale = static_cast<int32_t>(std::clamp<int64_t>(scale, 1, 7));
    overrides_[SettingId::kRenderScale] = overrides_.at(SettingId::kResolution);
    Value value; value.kind = ValueKind::kEnum;
    value.text = std::to_string(screen_plan_.draw_scale) + "x";
    override_values_[SettingId::kRenderScale] = value;
    value.kind = ValueKind::kResolution;
    value.width = screen_plan_.guest_size.width * screen_plan_.draw_scale;
    value.height = screen_plan_.guest_size.height * screen_plan_.draw_scale;
    override_values_[SettingId::kResolution] = value;
    if (service_) service_->SetOverrides(override_values_, overrides_);
  }
  if (screen_plan_.supported) {
    const bool mobile_window_orientation = schema::CurrentReleaseUsesMobileWindowOrientation();
    // The drawable is observed after the window has been created.
    ConfigureOrientations(false, false);
    if (profile_draw_scale_ && service_) {
      std::map<SettingId, Value> profiles;
      for (const auto id : {SettingId::kInterfaceResolution, SettingId::kGameplayResolution,
                            SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale})
        profiles[id] = BootResolutionProfile(id);
      const bool device_scale = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings());
      auto mode = mobile_render_scale_mode_;
      if (!device_scale && !title::settings_safe_graphics.Get() && !probe_render_active_)
        mode = ParseMobileRenderScaleMode(service_->EffectiveValue(SettingId::kMobileRenderScaleMode).text);
      ConfigureResolutionProfiles(service_->ResolutionProfileDisplay(), screen_plan_.draw_scale,
          device_scale, profiles,
          mobile_window_orientation || schema::UsesAdaptiveVideoModes(schema::CurrentReleaseSettings().platform),
          mode,
          mobile_mode_ceiling_, service_->EffectiveValue(SettingId::kAntiAliasing).text == "native",
          active_renderer_ == "d3d12");
      WriteRuntimeSetting("gpu.xenos.present_source_aspect", "true", rex::SettingLayer::kTitle);
      WriteRuntimeSetting("gpu.xenos.clear_caches_on_present_resize", "true", rex::SettingLayer::kTitle);
#if defined(RB_BLITZ_IOS)
      if (active_renderer_ == "vulkan") {
        // Queue defaults before the Vulkan settings and attachment cache initialize.
        for (const char* name : {"gpu.xenos.compact_rgba8_render_targets",
                                 "gpu.vulkan.apple_warm_resize_transfer_pipelines"}) {
          if (const auto result = SetTitleDefault(REX_SETTINGS(), name, "true"); !result)
            REXLOG_WARN("render: cannot configure {}: {}", name, result.error().GetDescription());
        }
        if (!title::settings_safe_graphics.Get()) {
          constexpr auto name = "gpu.vulkan.ios_trim_resize_targets";
          if (const auto result = SetTitleDefault(REX_SETTINGS(), name, "true"); !result)
            REXLOG_WARN("render: cannot configure {}: {}", name, result.error().GetDescription());
        }
      }
#endif
    }
    // Both halves of the guest size, because the title derives its width from its height and
    // the aspect the user picked is not one the title can compute (src/hooks/render_settings.h).
    SetBootRenderFrame(screen_plan_.guest_size.width, screen_plan_.guest_size.height);
    const auto crop = PortraitCropSize(screen_plan_.guest_size);
    SetBootPortraitFrame(crop.width, crop.height);
    REXLOG_INFO("settings_boot: guest render base {}x{}, draw scale {} (before graphics setup)",
                screen_plan_.guest_size.width, screen_plan_.guest_size.height,
                screen_plan_.draw_scale);
    // The HUD half of the same decision (src/hooks/hud_layout.h): how far every off-centre
    // HUD element moves to keep the pixel distance it has to its nearest edge. Exactly 0 for
    // a 16:9 base, so this line is the check that a 16:9 boot is untouched, and 320 px is the
    // number the 2560x1080 in-song capture is measured against.
    REXLOG_INFO("settings_boot: HUD re-anchor shift {:.4f} layout units, {:.1f} px",
                BootHudShiftUnits(), BootHudShiftPixels());
  }
  // The window and the presenter (P2): the frame was just decided, so the window that shows it and
  // the region the presenter scales it into are decided from the same number, here.
  ApplyWindowPolicy();
  if (service_) {
    GraphicsValues effective;
    for (const auto id : {SettingId::kRenderer, SettingId::kResolution,
                          SettingId::kInterfaceResolution, SettingId::kGameplayResolution,
                          SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale,
                          SettingId::kForce16By9,
                          SettingId::kInterfaceOrientation, SettingId::kGameplayOrientation, SettingId::kAspectRatio, SettingId::kRenderScale,
                          SettingId::kAntiAliasing, SettingId::kFiltering})
      effective[id] = BootResolutionProfile(id);
    if (MobileRenderScaleAutomatic())
      effective[SettingId::kMobileRenderScaleMode] =
          service_->EffectiveValue(SettingId::kMobileRenderScaleMode);
    std::string error;
    if (graphics_boot_.active() && !probe_render_active_ &&
        !graphics_boot_.Begin(effective, &error))
      REXLOG_WARN("settings_boot: {}", error);
    const auto active_profile = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings())
        ? SettingId::kInterfaceRenderScale : SettingId::kInterfaceResolution;
    const auto profile = BootResolutionProfile(active_profile);
    const auto source = IsMobileResolutionProfile(active_profile)
        ? service_->RenderScalePixels(active_profile, profile.integer)
        : ProfileResolution(profile.text, service_->ResolutionProfileDisplay());
    if (!probe_render_active_ && !BeginResolutionProfileFrame(active_profile, profile, source, screen_plan_)) {
      REXLOG_ERROR("settings_boot: startup render profile could not be protected by its journal");
      return false;
    }
  }
  if (profile_draw_scale_ && service_) {
    const bool mobile = schema::UsesDeviceRenderScale(schema::CurrentReleaseSettings());
    for (const auto id : {mobile ? SettingId::kInterfaceRenderScale : SettingId::kInterfaceResolution,
                          mobile ? SettingId::kGameplayRenderScale : SettingId::kGameplayResolution}) {
      const auto value = BootResolutionProfile(id);
      const auto pixels = mobile ? service_->RenderScalePixels(id, value.integer)
          : ProfileResolution(value.text, service_->ResolutionProfileDisplay());
      if (!ProfileGuestFrame(pixels, profile_draw_scale_).supported) {
        REXLOG_ERROR("settings_boot: requested render profile {}x{} cannot be represented exactly", pixels.width, pixels.height);
        std::string error;
        if (resolution_profile_state_.active() && !resolution_profile_state_.Rejected(&error))
          REXLOG_WARN("settings_boot: cannot record rejected render profile: {}", error);
        return false;
      }
    }
  }
  // Native-relative profiles must never initialize at a silently reduced Vulkan
  // multiplier. Arm recovery first so a clean setup refusal is recoverable too.
  if (profile_draw_scale_ && active_renderer_ == "vulkan") {
    // Driver plugins register after OnSettingsLoaded. The registry retains this
    // runtime-layer value and validates/replays it when Vulkan registers its owner.
    const auto admission = REX_SETTINGS().SetText(rex::SettingLayer::kRuntime,
                                                 "gpu.vulkan.resolution_scale_strict", "true");
    if (!admission) {
      REXLOG_ERROR("settings_boot: cannot require exact Vulkan render-scale admission: {}",
                  admission.error().GetDescription());
      return false;
    }
  }
  return true;
}

void SettingsBoot::ApplyInitialMobileDrawable(DisplayMode drawable) {
  if (!service_ || drawable.width <= 0 || drawable.height <= 0) return;
  const auto release = schema::CurrentReleaseSettings();
  if (!schema::UsesWindowOrientation(release)) return;
  if (!schema::UsesMobileWindowOrientation(release)) {
    const bool portrait = drawable.width < drawable.height;
    ConfigureOrientations(portrait, portrait);
    if (!profile_draw_scale_ || probe_render_active_) return;
    const bool device = schema::UsesDeviceRenderScale(release);
    const auto selected = BootResolutionProfile(device ? SettingId::kInterfaceRenderScale
                                                        : SettingId::kInterfaceResolution);
    const auto pixels = device ? service_->RenderScalePixels(SettingId::kInterfaceRenderScale, selected.integer)
                               : ProfileResolution(selected.text, service_->ResolutionProfileDisplay());
    const auto frame = PlanDesktopWindowFrame(pixels, drawable, profile_draw_scale_);
    if (!frame.target.supported) return;
    const auto size = frame.target.guest_size;
    SetBootRenderFrame(size.width, size.height);
    const auto crop = portrait ? size : PortraitCropSize(size);
    SetBootPortraitFrame(crop.width, crop.height);
    return;
  }
#if defined(RB_BLITZ_IOS)
  const auto basis = service_->ResolutionProfileDisplay();
#endif
  service_->SetMobileDrawableSize(drawable);
  const bool portrait = drawable.width < drawable.height;
  ConfigureOrientations(portrait, portrait);
  const auto selected = BootResolutionProfile(SettingId::kInterfaceRenderScale);
#if defined(RB_BLITZ_IOS)
  const auto mode = title::settings_safe_graphics.Get() || probe_render_active_
      ? MobileRenderScaleMode::kInactive : mobile_render_scale_mode_;
  const auto frame = PlanIOSInitialWindowFrame(basis, drawable, selected.integer, profile_draw_scale_, mode);
  if (frame.target.supported && portrait && IsAdaptiveMobileMode(mode) &&
      frame.source_pixels.height != selected.integer) {
    auto oriented = selected;
    oriented.integer = frame.source_pixels.height;
    if (!BeginResolutionProfileFrame(SettingId::kInterfaceRenderScale, oriented,
                                     frame.source_pixels, frame.target)) return;
  }
#else
  const auto frame = PlanMobileWindowFrame(drawable, selected.integer, profile_draw_scale_);
#endif
  if (!frame.target.supported) return;
  const auto size = frame.target.guest_size;
  SetBootRenderFrame(size.width, size.height);
  const auto crop = portrait ? size : PortraitCropSize(size);
  SetBootPortraitFrame(crop.width, crop.height);
}

void SettingsBoot::BeginStartupShaderCompilation() {
  // The graphics plugin registers Xenos settings after OnSettingsLoaded.
  // Apply this only once that plugin is loaded, before the guest can draw.
  // Async pipeline creation can skip the title's first logo/title draws while
  // their PSOs are pending, presenting only the guest clear (blue on D3D12,
  // black on Vulkan). Keep startup draws synchronous, then restore the prior
  // setting at the first usable menu.
  const auto setting = InspectRuntimeSetting("async_shader_compilation");
  if (!setting.registered) {
    REXLOG_WARN("settings_boot: startup shader setting is not registered");
    return;
  }
  if (setting.active_value == "true") {
    if (WriteRuntimeSetting("async_shader_compilation", "false", rex::SettingLayer::kRuntime).accepted() &&
        InspectRuntimeSetting("async_shader_compilation").active_value == "false") {
      restore_async_shader_compilation_ = true;
      REXLOG_INFO("settings_boot: shader compilation is synchronous during startup");
    } else {
      REXLOG_WARN("settings_boot: could not make startup shader compilation synchronous");
    }
  }
}

void SettingsBoot::RestoreAsyncShaderCompilation() {
  if (!restore_async_shader_compilation_) return;
  if (!WriteRuntimeSetting("async_shader_compilation", "true", rex::SettingLayer::kRuntime).accepted()) {
    REXLOG_WARN("settings_boot: could not restore asynchronous shader compilation");
    return;
  }
  restore_async_shader_compilation_ = false;
  REXLOG_INFO("settings_boot: asynchronous shader compilation restored at usable menu");
}

void SettingsBoot::MenuFrame() {
  if (menu_presented_ || (!graphics_boot_.active() && !display_preview_recovery_pending_) ||
      !presented_probe_) return;
  // The shell poll proves the menu is active. Wait several frames, then verify an
  // actual guest GPU image; process creation or a black host window isn't success.
  if (++menu_frames_ % 30 != 0) return;
  std::lock_guard lock(graphics_marker_mutex_);
  if (menu_presented_) return;
  if (ObserveResolutionAllocationFailure()) return;
  if (!presented_probe_()) return;
  std::string error;
  if (graphics_boot_.active() && !probe_render_active_ && !graphics_marker_attempted_) {
    graphics_marker_attempted_ = true;
    if (graphics_boot_.Presented(&error)) {
      REXLOG_INFO("settings_boot: presented menu frame; graphics marked last-known-good");
    } else {
      REXLOG_WARN("settings_boot: cannot mark graphics ready: {}", error);
    }
  }
  if (display_preview_recovery_pending_) {
    error.clear();
    if (ClearUnconfirmedDisplayPreview(paths_.settings_file, &error)) {
      display_preview_recovery_pending_ = false;
      REXLOG_INFO("settings_boot: presented previous display mode; unconfirmed preview recovered");
    } else {
      REXLOG_WARN("settings_boot: presented previous display mode but preview marker remains: {}",
                  error);
    }
  }
  // A failed marker removal must be retried while this verified menu frame is
  // available. Otherwise the next boot would recover an already-recovered mode.
  menu_presented_ = !display_preview_recovery_pending_;
}

void SettingsBoot::Closing() {
  std::lock_guard lock(graphics_marker_mutex_);
  menu_presented_ = true;
  std::string error;
  ObserveResolutionAllocationFailure();
  if (!graphics_boot_.Closed(&error)) REXLOG_WARN("settings_boot: {}", error);
  if (!resolution_profile_state_.Closed(&error))
    REXLOG_WARN("settings_boot: {}", error);
}

void SettingsBoot::NoteGraphicsStartupFailure() {
  std::lock_guard lock(graphics_marker_mutex_);
  if (probe_render_active_ || title::settings_safe_graphics.Get() || !graphics_boot_.active())
    return;
  std::string error;
  if (!graphics_boot_.Rejected(&error))
    REXLOG_WARN("settings_boot: cannot record graphics startup refusal: {}", error);
}

// ------------------------------------------------------------------------------------------------
// 3. OnPostLoadXexImage (after ultimate::Configure)
// ------------------------------------------------------------------------------------------------

void SettingsBoot::AfterLoadXexImage(const std::string& active_renderer, bool retail_executable) {
  active_renderer_ = active_renderer.empty() ? kFallbackBackend : active_renderer;

  // --- the provider reaches the service -----------------------------------------------------
  const auto& provider = ::rb_blitz::ultimate::Provider();
  const auto license_mask = InspectRuntimeSetting("license_mask").active_value;
  const bool full_license = license_mask == std::to_string(kPurchasedLicenseMask);
  const auto mode = ultimate::ModeFromValue(title::ultimate_mode.Get());
  capability_snapshot_.active_target = mode != ultimate::Mode::kOff || provider.active_target
      ? profile::LaunchTarget::kUltimate
      : license_mask == std::to_string(kTrialLicenseMask) ? profile::LaunchTarget::kDemo
                                                         : profile::LaunchTarget::kCommon;
  const bool retail_content = retail_executable && !ultimate::HasMergedPayload();
  const bool safe_mode = title::settings_safe_graphics.Get();
  capability_snapshot_.offline_powerups_eligible = offline_powerups::Eligible(
      capability_snapshot_.active_target, full_license, retail_content, safe_mode);
  if (!capability_snapshot_.offline_powerups_eligible) {
    REXLOG_INFO("offline_powerups: ineligible (mode={}, license_mask={}, retail_executable={}, "
                "merged_payload={}, safe_mode={})", title::ultimate_mode.Get(), license_mask,
                retail_executable, ultimate::HasMergedPayload(), safe_mode);
  }
  if (service_) {
    capability_snapshot_.provider.installed = provider.payload_present;
    capability_snapshot_.provider.compatible = provider.Active();
    capability_snapshot_.provider.active = provider.Active();
    ++capability_snapshot_.revision;
    service_->SetCapabilities(capability_snapshot_);
    service_->SetProviderValues(provider.values);
    service_->SetProviderDefaults(ultimate_adapter::DefaultsFromShape(provider.shape));
  }
  if (service_ && provider.payload_present && provider.shape.ok) {
    std::map<SettingId, std::vector<Choice>> choices;
    for (const auto& binding : ultimate_adapter::RowBindings()) {
      const auto found = provider.choices.find(std::string(binding.variable));
      if (found != provider.choices.end())
        for (const auto& token : found->second) choices[binding.id].push_back({token, token});
    }
    service_->SetProviderChoices(std::move(choices));
    provider_sink_ = std::make_unique<InstalledProviderSink>();
    service_->SetProviderSink(provider_sink_.get());
    // Installing the sink is where the service tries to finish an interrupted save (its commit
    // journal). Say so: a journal that cannot be completed is set aside by the next save rather
    // than left to refuse it, and this line is the only record of what it held.
    const std::string note = service_->TakeRecoveryNote();
    if (!note.empty()) {
      REXLOG_WARN("settings_boot: {}", note);
    }
    const auto hud_defaults = service_->ApplyFirstBootMobileHudDefaults();
    if (hud_defaults.provider_written)
      REXLOG_INFO("settings_boot: fresh mobile profile keeps the base HUD and disables Ultimate HUD extras");
    for (const auto& error : hud_defaults.errors)
      REXLOG_WARN("settings_boot: mobile HUD defaults: {}", error);
  }
  REXLOG_INFO("settings_boot: the provider is {} ({}); {} value(s) reach the store",
              provider.Active() ? "active" : "not active",
              provider.summary.empty() ? "no payload" : provider.summary, provider.values.size());
  // Provider edits share the service's transaction and recovery journal. Merely opening
  // the menu never writes the provider file; achievements use the confirmed guest action.

  // --- the guest channel's store ---------------------------------------------------------
  // With a store, the menu's edits go through the service (settings.toml, transactions, a durable
  // commit). Without one (nowhere to keep settings) the channel keeps P1's in-memory sink rather
  // than pointing at a store that could never write.
  if (sink_) {
    ::rb_blitz::settings::bridge::InstallSink(sink_.get(), sink_.get());
    // The restart prompt asks *this* rather than the sink's sticky "a restart-scoped change was
    // committed" bit: the two differ for a value changed and changed back (no prompt), and for a
    // hot row whose live write failed (prompt, and the sticky bit alone would miss it when the
    // commit itself reported no restart).
    sink_->SetRestartPendingQuery([this] { return RestartPending(); });
    sink_->SetRenderScaleRiskQuery([this](SettingId id, const Value& value) {
      return MobileRenderScaleHighRisk(id, value);
    });
  }
}

// ------------------------------------------------------------------------------------------------
// 4. OnPreLaunchModule
// ------------------------------------------------------------------------------------------------

void SettingsBoot::FinishInit() {
  // Read back what this module wrote. `SetFlagFromConfig` returning true does not prove the value
  // won (contracts ÃƒÆ’Ã¢â‚¬Å¡Ãƒâ€šÃ‚Â§4.2): it can mean a higher-priority value was left in place, and a *later* write
  // at the same rank - the game's own rb_blitz.toml - beats this one. A row the player cannot change
  // has to say so instead of saving a value that never takes effect.
  if (!service_) return;
#if defined(RB_BLITZ_IOS)
  if (profile_draw_scale_ && active_renderer_ == "vulkan") {
    for (const char* name : {"gpu.xenos.compact_rgba8_render_targets",
                             "gpu.vulkan.ios_trim_resize_targets",
                             "gpu.vulkan.retire_unused_targets_on_resize",
                             "gpu.vulkan.apple_warm_resize_transfer_pipelines"}) {
      if (const auto value = InspectRuntimeSetting(name); value.registered)
        REXLOG_INFO("render: iOS resize {}={}", name, value.active_value);
      else
        REXLOG_WARN("render: iOS resize setting {} is unavailable", name);
    }
  }
#endif
  size_t verified = 0;
  for (Applied& row : applied_) {
    const std::string actual = InspectRuntimeSetting(row.cvar).active_value;
    row.verified = actual == row.expected;
    if (row.verified) {
      ++verified;
      continue;
    }
    overrides_[row.id] = OverrideSourceFor(InspectRuntimeSetting(row.cvar).staged_source);
    const Descriptor* descriptor = service_ ? service_->DescriptorFor(row.id) : nullptr;
    Value parsed;
    if (descriptor != nullptr && schema::ParseTokenToValue(*descriptor, actual, &parsed)) {
      override_values_[row.id] = parsed;
    }
    REXLOG_WARN("settings_boot: '{}' = '{}' did not stand (the effective value is '{}'); the row "
                "is reported as overridden and editing it would not take effect",
                row.cvar, row.expected, actual);
  }
  // Include explicit flags for rows with no saved preference, and decode compound
  // settings as a group rather than parsing a backend integer as a UI token.
  for (const auto& descriptor : service_->descriptors()) {
    const auto id = descriptor.id;
    std::vector<std::string> names;
    if (id == SettingId::kTarget) names = {"ultimate_mode", "license_mask"};
    else if (id == SettingId::kResolution || id == SettingId::kRenderScale)
      names = {"gpu.resolution_scale_x", "gpu.resolution_scale_y"};
    else if (id == SettingId::kAntiAliasing) names = {"native_2x_msaa", "swap_post_effect"};
    else if (id == SettingId::kFiltering) names = {"anisotropic_override"};
    else if (id == SettingId::kDisplay) names = {"ui.fullscreen", "ui.fullscreen_exclusive"};
    else if (!CvarForSetting(id).empty()) names.emplace_back(CvarForSetting(id));
    for (const auto& name : names) {
      const auto source = InspectRuntimeSetting(name).staged_source;
      if (source == rex::SettingLayer::kDefault) continue;
      const auto actual = InspectRuntimeSetting(name).active_value;
      const bool ours = id == SettingId::kLanguage
          ? source == rex::SettingLayer::kTitle
          : !HigherRank(source) && std::any_of(applied_.begin(), applied_.end(),
              [&](const Applied& row) { return row.cvar == name && row.expected == actual; });
      if (!ours) {
        const auto candidate = OverrideSourceFor(source);
        if (!overrides_.contains(id) || SourceRank(candidate) > SourceRank(overrides_[id]))
          overrides_[id] = candidate;
      }
    }
    if (!overrides_.contains(id) || names.empty()) continue;
    Value value = service_->EffectiveValue(id);
    const auto flag = [](const char* name) { return InspectRuntimeSetting(name).active_value; };
    if (id == SettingId::kLanguage) {
      const auto configured = ReadSdkSetting<rex::u32>("kernel.user_language");
      value.text = configured == 0 ? "auto" : localization::LocaleForLanguageId(configured);
    } else if (id == SettingId::kTarget) {
      value.text = flag("ultimate_mode") == "1" ? "ultimate" :
          flag("license_mask") == "0" ? "demo" : "common";
    } else if (id == SettingId::kResolution || id == SettingId::kRenderScale) {
      int64_t scale = 1;
      if (const auto uniform=UniformResolutionScale()) scale=*uniform;
      else {
        const auto x=ReadSdkSetting<rex::i32>("gpu.resolution_scale_x");
        const auto y=ReadSdkSetting<rex::i32>("gpu.resolution_scale_y");
        if (id==SettingId::kRenderScale) value.text=std::to_string(x)+"x"+std::to_string(y);
        else {
          value.width=(screen_plan_.supported ? screen_plan_.guest_size.width : 1280)*x;
          value.height=(screen_plan_.supported ? screen_plan_.guest_size.height : 720)*y;
        }
        override_values_[id]=value;
        continue;
      }
      scale = std::clamp<int64_t>(scale, 1, 7);
      if (id == SettingId::kRenderScale) {
        value.text = std::to_string(scale) + "x";
      } else {
        value.width = static_cast<int32_t>((screen_plan_.supported ? screen_plan_.guest_size.width : 1280) * scale);
        value.height = static_cast<int32_t>((screen_plan_.supported ? screen_plan_.guest_size.height : 720) * scale);
      }
    } else if (id == SettingId::kAntiAliasing) {
      const auto post = flag("swap_post_effect");
      value.text = post == "fxaa" || post == "fxaa_extreme" ? post :
          flag("native_2x_msaa") == "true" ? "native" : "none";
    } else if (id == SettingId::kFiltering) {
      const auto actual = flag("anisotropic_override");
      for (const auto token : {"native", "none", "1x", "2x", "4x", "8x", "16x"}) {
        int32_t encoded;
        if (FilteringToCvarValue(token, &encoded) && actual == std::to_string(encoded)) value.text = token;
      }
    } else if (id == SettingId::kDisplay) {
      // Decode the pair back into one token: fullscreen wins when it is set, else borderless, else
      // the plain window.
      value.text = ActiveDisplayMode();
    } else if (value.kind == ValueKind::kList) {
      value.list.clear();
      const std::string csv = InspectRuntimeSetting(names.front()).active_value;
      for (size_t start = 0; start < csv.size();) {
        const size_t end = csv.find(',', start);
        value.list.push_back(csv.substr(start, end == std::string::npos ? end : end - start));
        if (end == std::string::npos) break;
        start = end + 1;
      }
    } else {
      schema::ParseTokenToValue(descriptor, InspectRuntimeSetting(names.front()).active_value, &value);
    }
    override_values_[id] = std::move(value);
  }
  // Startup configuration selects the initial native mode. The guest preview
  // takes runtime ownership and can change it, unless the SDK explicitly locks it.
  const auto fullscreen = REX_SETTINGS().Find("ui.fullscreen");
  const auto exclusive = REX_SETTINGS().Find("ui.fullscreen_exclusive");
  if (fullscreen && exclusive && !(*fullscreen)->IsFrozen() && !(*exclusive)->IsFrozen() &&
      (*fullscreen)->GetLayer() != rex::SettingLayer::kLock &&
      (*exclusive)->GetLayer() != rex::SettingLayer::kLock) {
    overrides_.erase(SettingId::kDisplay);
    override_values_.erase(SettingId::kDisplay);
    auto mode = service_->EffectiveValue(SettingId::kDisplay);
    mode.text = ActiveDisplayMode();
    service_->SetBootValues({{SettingId::kDisplay, mode}}, "settings.graphics.startup_mode");
  }
  service_->SetOverrides(override_values_, overrides_);
  if (rb_blitz::settings::title::settings_safe_graphics.Get()) {
    for (const auto id : {SettingId::kResolution, SettingId::kRenderScale, SettingId::kRenderer,
                          SettingId::kAntiAliasing, SettingId::kFiltering}) {
      overrides_.erase(id);
      override_values_.erase(id);
    }
    service_->SetOverrides(override_values_, overrides_);
  }
  // Start the restart prompt's running baseline at the boot-effective values. Successful hot
  // writes advance it later; a failed revert must still compare against the last live value.
  for (const auto& descriptor : service_->descriptors()) {
    running_values_[descriptor.id] = BootResolutionProfile(descriptor.id);
  }
  application_ledger_.Seed(running_values_);
  for (const auto& descriptor : service_->descriptors()) {
    if (const auto* record = application_ledger_.Find(descriptor.id))
      service_->SetApplicationRecord(descriptor.id, *record);
  }
  REXLOG_INFO("settings_boot: {} of {} applied value(s) stood; {} row(s) are owned by an explicit "
              "source",
              verified, applied_.size(), overrides_.size());
}

void SettingsBoot::SetMenuRows(std::vector<Choice> rows) {
  // Two tables, one list: the schema resolves the row's choices (what the store validates against)
  // and the service is what the UI reads. Both are the *effective* main menu's rows - the caller has
  // the record bytes, because that is where the menu actually is.
  schema::SetMenuRows(rows);
  if (service_) {
    service_->SetMenuRows(std::move(rows));
  }
}

void SettingsBoot::NoteRestartRows(const std::vector<SettingId>& rows) {
  for (const SettingId id : rows) {
    if (std::find(restart_rows_noted_.begin(), restart_rows_noted_.end(), id) ==
        restart_rows_noted_.end()) {
      restart_rows_noted_.push_back(id);
    }
  }
}

uint64_t SettingsBoot::NoteCommittedRows(const std::map<SettingId, Value>& changed,
                                          const HotApplyPlan& plan, uint64_t revision) {
  const uint64_t live_generation = application_ledger_.Queue(revision, plan.live,
                                                              ApplyBoundary::kNow);
  application_ledger_.Queue(revision, plan.deferred_menu, ApplyBoundary::kMenuReturn);
  application_ledger_.Queue(revision, plan.deferred_song, ApplyBoundary::kNextSong);
  std::map<SettingId, Value> restart;
  for (SettingId id : plan.pending_restart) {
    if (const auto value = changed.find(id); value != changed.end()) restart[id] = value->second;
  }
  application_ledger_.Queue(revision, restart, ApplyBoundary::kProcessRestart);
  if (service_) {
    for (const auto& [id, value] : changed) {
      if (const auto* record = application_ledger_.Find(id)) {
        service_->SetApplicationRecord(id, *record);
        if (application_diagnostics_logged_ < 96) {
          std::string old_value = ValueToString(record->running);
          std::string new_value = ValueToString(value);
          old_value.resize(std::min<size_t>(old_value.size(), 96));
          new_value.resize(std::min<size_t>(new_value.size(), 96));
          REXLOG_INFO("settings_apply: request {} rev={} gen={} boundary={} old='{}' new='{}'",
                      SettingIdToken(id), record->revision, record->generation,
                      ApplyBoundaryToken(record->boundary), old_value, new_value);
          ++application_diagnostics_logged_;
        }
      }
    }
  }
  return live_generation;
}

namespace {
bool MenuRefreshOwns(SettingId id, MenuRefreshSurface surface) {
  if (surface == MenuRefreshSurface::kPause) return IsPauseMenuSetting(id);
  if (surface == MenuRefreshSurface::kHeaders)
    return id == SettingId::kShowMessages || id == SettingId::kShowRecommendations;
  return id == SettingId::kHideMainMenu || id == SettingId::kHiddenMainMenu ||
         id == SettingId::kRefreshMusicLibrary || id == SettingId::kPlayCurrentSong ||
         id == SettingId::kHideDownloadContent || id == SettingId::kHideExitGame;
}
bool NextSongRefreshOwns(SettingId id) {
  return id == SettingId::kHideHud || id == SettingId::kProgressBar ||
         id == SettingId::kShowTimer || id == SettingId::kShowSteak ||
         id == SettingId::kInputViewer;
}
}  // namespace

void SettingsBoot::NoteMenuReturnRows(const std::map<SettingId, Value>& changed,
                                      uint64_t revision) {
  if (!service_) return;
  std::map<SettingId, Value> deferred;
  for (const auto& [id, value] : changed)
    if (!service_->IsOverridden(id) &&
        schema::StrategyOf(id) != ApplicationStrategy::kMenuReturn &&
        (MenuRefreshOwns(id, MenuRefreshSurface::kRows) ||
         MenuRefreshOwns(id, MenuRefreshSurface::kHeaders)))
      deferred[id] = value;
  if (deferred.empty()) return;
  application_ledger_.Queue(revision, deferred, ApplyBoundary::kMenuReturn);
  for (const auto& [id, value] : deferred) {
    (void)value;
    if (const auto* record = application_ledger_.Find(id))
      service_->SetApplicationRecord(id, *record);
    if (application_diagnostics_logged_ < 96) {
      REXLOG_INFO("settings_apply: defer {} rev={} gen={} boundary=menu_return",
                  SettingIdToken(id), revision, application_ledger_.Find(id)->generation);
      ++application_diagnostics_logged_;
    }
  }
}

void SettingsBoot::AcknowledgeMenuRefresh(MenuRefreshSurface surface, uint64_t revision) {
  // A callback may precede an unrelated settings save. Each row still needs
  // its own saved revision at or before the visibility snapshot it consumed.
  if (!service_) return;
  for (const auto& descriptor : service_->descriptors()) {
    const SettingId id = descriptor.id;
    if (!MenuRefreshOwns(id, surface)) continue;
    const ApplicationRecord* record = application_ledger_.Find(id);
    if (!record || record->boundary != ApplyBoundary::kMenuReturn ||
        record->phase != ApplyPhase::kDeferred ||
        record->revision > revision ||
        !ValueEquals(record->saved, service_->EffectiveValue(id))) continue;
    const Value applied = record->saved;
    const uint64_t generation = record->generation;
    if (application_diagnostics_logged_ < 96) {
      REXLOG_INFO("settings_apply: consumer {} rev={} gen={} surface={} value='{}'",
                  SettingIdToken(id), revision, generation,
                  surface == MenuRefreshSurface::kPause ? "pause" :
                  surface == MenuRefreshSurface::kRows ? "rows" : "headers",
                  ValueToString(applied).substr(0, 96));
      ++application_diagnostics_logged_;
    }
    NoteAppliedRows({{id, applied}}, {{id, HotApplyStatus::kApplied, {}}}, generation);
  }
}

void SettingsBoot::NoteNextSongRows(const std::map<SettingId, Value>& changed,
                                    uint64_t revision) {
  if (!service_ || !service_->capabilities().provider.active ||
      !service_->capabilities().provider.compatible) return;
  std::map<SettingId, Value> deferred;
  for (const auto& [id, value] : changed)
    if (NextSongRefreshOwns(id) && schema::StrategyOf(id) == ApplicationStrategy::kRestart &&
        !service_->IsOverridden(id)) deferred[id] = value;
  if (deferred.empty()) return;
  application_ledger_.Queue(revision, deferred, ApplyBoundary::kNextSong);
  for (const auto& [id, value] : deferred) {
    (void)value;
    const auto* record = application_ledger_.Find(id);
    if (!record) continue;
    service_->SetApplicationRecord(id, *record);
    if (application_diagnostics_logged_ < 96) {
      REXLOG_INFO("settings_apply: defer {} rev={} gen={} boundary=next_song",
                  SettingIdToken(id), revision, record->generation);
      ++application_diagnostics_logged_;
    }
  }
}

void SettingsBoot::AcknowledgeNextSongRefresh(uint64_t revision) {
  if (!service_) return;
  for (const auto& descriptor : service_->descriptors()) {
    const SettingId id = descriptor.id;
    if (NextSongRefreshOwns(id) && schema::StrategyOf(id) != ApplicationStrategy::kNextSong)
      AcknowledgeNextSongSetting(id, revision);
  }
}

bool SettingsBoot::NextSongSettingPending(SettingId id, uint64_t revision) const {
  const ApplicationRecord* record = application_ledger_.Find(id);
  return service_ && record && record->boundary == ApplyBoundary::kNextSong &&
         record->phase == ApplyPhase::kDeferred && record->revision <= revision &&
         ValueEquals(record->saved, service_->EffectiveValue(id));
}

void SettingsBoot::AcknowledgeNextSongSetting(SettingId id, uint64_t revision) {
  if (!NextSongSettingPending(id, revision)) return;
  const ApplicationRecord* record = application_ledger_.Find(id);
  const Value applied = record->saved;
  const uint64_t generation = record->generation;
  if (application_diagnostics_logged_ < 96) {
    REXLOG_INFO("settings_apply: consumer {} rev={} gen={} surface=song value='{}'",
                SettingIdToken(id), revision, generation, ValueToString(applied).substr(0, 96));
    ++application_diagnostics_logged_;
  }
  NoteAppliedRows({{id, applied}}, {{id, HotApplyStatus::kApplied, {}}}, generation);
}

void SettingsBoot::NoteSongSelectionRows(const std::map<SettingId, Value>& changed,
                                         uint64_t revision) {
  if (!service_ || !service_->capabilities().provider.active ||
      !service_->capabilities().provider.compatible ||
      schema::StrategyOf(SettingId::kShowPb) != ApplicationStrategy::kRestart ||
      service_->IsOverridden(SettingId::kShowPb)) return;
  const auto found = changed.find(SettingId::kShowPb);
  if (found == changed.end()) return;
  application_ledger_.Queue(revision, {{found->first, found->second}}, ApplyBoundary::kNextSong);
  if (const auto* record = application_ledger_.Find(SettingId::kShowPb)) {
    service_->SetApplicationRecord(SettingId::kShowPb, *record);
    if (application_diagnostics_logged_ < 96) {
      REXLOG_INFO("settings_apply: defer {} rev={} gen={} boundary=next_song_selection",
                  SettingIdToken(SettingId::kShowPb), revision, record->generation);
      ++application_diagnostics_logged_;
    }
  }
}

void SettingsBoot::AcknowledgeSongSelectionRefresh(uint64_t revision) {
  if (!service_) return;
  const auto* record = application_ledger_.Find(SettingId::kShowPb);
  if (!record || record->boundary != ApplyBoundary::kNextSong ||
      record->phase != ApplyPhase::kDeferred || record->revision > revision ||
      !ValueEquals(record->saved, service_->EffectiveValue(SettingId::kShowPb))) return;
  const Value applied = record->saved;
  const uint64_t generation = record->generation;
  if (application_diagnostics_logged_ < 96) {
    REXLOG_INFO("settings_apply: consumer {} rev={} gen={} surface=song_selection value='{}'",
                SettingIdToken(SettingId::kShowPb), revision, generation,
                ValueToString(applied).substr(0, 96));
    ++application_diagnostics_logged_;
  }
  NoteAppliedRows({{SettingId::kShowPb, applied}},
                  {{SettingId::kShowPb, HotApplyStatus::kApplied, {}}}, generation);
}

void SettingsBoot::NoteControllerLayoutQueued(SettingId id, uint64_t ticket, uint64_t generation,
                                              const Value& value) {
  if (!service_ || ticket == 0 || value.kind != ValueKind::kEnum) return;
  const auto* record = application_ledger_.Find(id);
  if (!record || record->generation != generation || record->phase != ApplyPhase::kQueued ||
      !ValueEquals(record->saved, value)) return;
  controller_layout_queue_.insert_or_assign(id, QueuedControllerLayout{ticket, generation, value});
  if (application_diagnostics_logged_ < 96) {
    REXLOG_INFO("settings_apply: defer {} rev={} gen={} boundary=next_gpu_frame ticket={}",
                SettingIdToken(id), record->revision, generation, ticket);
    ++application_diagnostics_logged_;
  }
}

void SettingsBoot::AcknowledgeControllerLayout(uint64_t ticket, const std::string& scheme) {
  if (!service_ || ticket == 0) return;
  for (auto it = controller_layout_queue_.begin(); it != controller_layout_queue_.end();) {
    const auto& [id, queued] = *it;
    // A pad change can supersede this texture request while leaving both preferences intact.
    if (ticket < queued.ticket) {
      ++it;
      continue;
    }
    const auto* record = application_ledger_.Find(id);
    if (record && record->generation == queued.generation && record->phase == ApplyPhase::kQueued &&
        ValueEquals(service_->EffectiveValue(id), queued.value)) {
      if (application_diagnostics_logged_ < 96) {
        REXLOG_INFO("settings_apply: consumer {} rev={} gen={} surface=gpu_frame ticket={} layout='{}'",
                    SettingIdToken(id), record->revision, queued.generation, ticket, scheme);
        ++application_diagnostics_logged_;
      }
      NoteAppliedRows({{id, queued.value}}, {{id, HotApplyStatus::kApplied, {}}}, queued.generation);
    }
    it = controller_layout_queue_.erase(it);
  }
}

bool SettingsBoot::ObserveResolutionAllocationFailure() {
  if (resolution_allocation_failed_) return true;
  if (!resolution_failure_probe_ || !resolution_failure_probe_()) return false;
  resolution_allocation_failed_ = true;
  std::string error;
  if (resolution_profile_state_.active() && !resolution_profile_state_.Rejected(&error))
    REXLOG_WARN("settings_boot: cannot record rejected render allocation: {}", error);
#if defined(RB_BLITZ_IOS)
  if (IsAdaptiveMobileMode(CurrentMobileGraphicsMode()))
    REXLOG_ERROR("settings_boot: render allocation failed; relaunch will retain adaptive graphics");
  else
#endif
    REXLOG_ERROR("settings_boot: render allocation failed; recorded the failure for graphics recovery");
  if (resolution_failure_handler_) resolution_failure_handler_();
  return true;
}

bool SettingsBoot::BeginResolutionProfileFrame(SettingId id, const Value& value, DisplayMode pixels,
                                              const GuestScreenPlan& frame, bool automatic_trial) {
  if (!service_ || !IsResolutionProfile(id)) return false;
  const std::array dimensions{pixels.width, pixels.height, frame.guest_size.width,
                              frame.guest_size.height, frame.draw_scale};
  std::lock_guard lock(graphics_marker_mutex_);
  std::string error;
  if (ObserveResolutionAllocationFailure()) return false;
  auto running_mode = MobileRenderScaleMode::kInactive;
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID) || defined(RB_BLITZ_XBOX_UWP)
  running_mode = CurrentMobileGraphicsMode();
#endif
  // Arm actual allocation changes, not saves awaiting restart. Re-arming the
  // unchanged running frame against a newly saved high profile would mark that
  // request failed on an intentional restart before it has ever been attempted.
  if (resolution_active_context_ == id && resolution_active_frame_ == dimensions &&
      resolution_active_mode_ == running_mode) return true;
  GraphicsValues requested = mobile_automatic_recovery_request_;
  if (!requested.empty() && running_mode != MobileRenderScaleMode::kInactive) {
    requested[SettingId::kMobileRenderScaleMode].text = MobileRenderScaleModeToken(running_mode);
#if defined(RB_BLITZ_XBOX_UWP)
    // Attribute a live refusal to the same request a cold start would try.
    const int startup_tier = XboxModeHeight(running_mode);
    for (const auto profile : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale})
      requested.at(profile).integer = startup_tier;
#endif
  }
  if (requested.empty()) {
    for (const auto setting : {SettingId::kRenderer, SettingId::kResolution,
                            SettingId::kInterfaceResolution, SettingId::kGameplayResolution,
                            SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale,
                            SettingId::kForce16By9,
                            SettingId::kInterfaceOrientation, SettingId::kGameplayOrientation,
                            SettingId::kAspectRatio, SettingId::kRenderScale,
                            SettingId::kAntiAliasing, SettingId::kFiltering}) {
      if (schema::UsesWindowOrientation(schema::CurrentReleaseSettings()) && schema::IsOrientationPreference(setting))
        continue;
      requested[setting] = service_->RequestedValue(setting);
    }
    if (resolution_active_context_ != SettingId::kUnknown) {
      const auto snapshot = service_->GetSnapshot();
      const bool saved_restart = std::any_of(snapshot.fields.begin(), snapshot.fields.end(),
          [&](const FieldState& field) {
            return !service_->IsOverridden(field.id) && field.restart_required &&
                (IsResolutionProfile(field.id) || field.id == SettingId::kInterfaceOrientation ||
                 field.id == SettingId::kGameplayOrientation || field.id == SettingId::kForce16By9 ||
                 field.id == SettingId::kRenderer || field.id == SettingId::kMobileRenderScaleMode);
          });
      if (saved_restart) {
        // A context switch must be attributed to the profiles this process
        // is running when a saved capacity or orientation is awaiting reopen.
        for (const auto& field : snapshot.fields)
          if (requested.contains(field.id)) requested[field.id] = field.running;
        requested[id] = value;
      }
    }
  }
  // Mobile's backend reports a confirmed allocation refusal separately.
  // Keep the active tier in memory and persist the refusal if it occurs.
  // Synchronous file replacement during each adaptive resize stalls the draw.
  const auto fingerprint = ResolutionToken(pixels) + "/" + ResolutionToken(frame.guest_size) +
      "@" + std::to_string(frame.draw_scale);
  if (!resolution_profile_state_.active()) {
    if (pixels.height > 720) return false;
  } else if (!resolution_profile_state_.Begin(requested, id, fingerprint, &error,
                                             running_mode == MobileRenderScaleMode::kInactive &&
                                                 !automatic_trial)) {
    REXLOG_WARN("settings_boot: render profile attempt could not be recorded: {}", error);
    if (pixels.height > 720 || frame.draw_scale > 1) return false;
  }
  resolution_active_context_ = id;
  resolution_active_mode_ = running_mode;
  resolution_active_frame_ = dimensions;
  return true;
}

void SettingsBoot::NoteResolutionProfileQueued(SettingId id, uint64_t generation, const Value& value) {
  resolution_profiles_queued_[id] = {generation, value};
}

void SettingsBoot::NoteAntiAliasingQueued(uint64_t ticket, uint64_t generation, const Value& value) {
  anti_aliasing_ticket_ = ticket;
  NoteResolutionProfileQueued(SettingId::kAntiAliasing, generation, value);
}

void SettingsBoot::ObserveAntiAliasingReceipt() {
  if (!anti_aliasing_ticket_) return;
  const auto receipt = PollAntiAliasingReceipt();
  if (!receipt || receipt->ticket != anti_aliasing_ticket_) return;
  anti_aliasing_ticket_ = 0;
  const auto queued = resolution_profiles_queued_.find(SettingId::kAntiAliasing);
  if (queued == resolution_profiles_queued_.end()) return;
  const Value value = queued->second.second;
  AcknowledgeResolutionProfile(SettingId::kAntiAliasing, value, receipt->applied,
                               receipt->applied ? "" : "the GPU did not apply the swap filter");
}

void SettingsBoot::AcknowledgeResolutionProfile(SettingId id, const Value& value, bool applied,
                                                const std::string& error) {
  const auto queued = resolution_profiles_queued_.find(id);
  if (queued == resolution_profiles_queued_.end() || !ValueEquals(queued->second.second, value)) return;
  const auto generation = queued->second.first;
  resolution_profiles_queued_.erase(queued);
  if (!applied && id == SettingId::kForce16By9 && service_) {
    const auto running = running_values_.find(id);
    if (running != running_values_.end()) service_->SetResolutionProfileAspect(running->second.boolean);
  }
  NoteAppliedRows({{id, value}}, {{id, applied ? HotApplyStatus::kApplied : HotApplyStatus::kFailed, error}},
                  generation);
  if (!applied) NoteRestartRows({id});
}

void SettingsBoot::NoteAppliedRows(const std::map<SettingId, Value>& requested,
                                   const std::vector<HotApplyOutcome>& outcomes,
                                   uint64_t generation) {
  for (const HotApplyOutcome& outcome : outcomes) {
    const auto value = requested.find(outcome.id);
    application_ledger_.Complete(outcome.id, generation, outcome.status,
                                  outcome.status == HotApplyStatus::kApplied && value != requested.end()
                                      ? std::optional<Value>(value->second) : std::nullopt,
                                  outcome.error);
    // The ledger reconciles late completions against the newest request. Use its actual running
    // value, and clear a fallback only when that reconciliation says the saved value is applied.
    if (const auto* record = application_ledger_.Find(outcome.id)) {
      running_values_[outcome.id] = record->running;
      if (record->phase == ApplyPhase::kApplied) {
        std::erase(restart_rows_noted_, outcome.id);
      }
    }
    if (service_) {
      if (const auto* record = application_ledger_.Find(outcome.id))
        service_->SetApplicationRecord(outcome.id, *record);
    }
    if (application_diagnostics_logged_ < 96) {
      const ApplicationRecord* record = application_ledger_.Find(outcome.id);
      REXLOG_INFO("settings_apply: ack {} rev={} gen={} status={} phase={} running='{}' reason='{}'",
                  SettingIdToken(outcome.id), record ? record->revision : 0, generation,
                  HotApplyStatusToken(outcome.status),
                  record ? ApplyPhaseToken(record->phase) : "unknown",
                  record ? ValueToString(record->running).substr(0, 96) : std::string{},
                  outcome.error.substr(0, 96));
      ++application_diagnostics_logged_;
    }
  }
}

bool SettingsBoot::RestartPending() const {
  if (!service_ || running_values_.empty()) {
    return false;
  }
  // Rows an explicit source owns are not editable, so they can never be the reason for a prompt.
  std::map<SettingId, Value> current;
  for (const auto& descriptor : service_->descriptors()) {
    if (profile_draw_scale_ && (descriptor.id == SettingId::kAspectRatio ||
                               descriptor.id == SettingId::kRenderScale)) continue;
    if (MobileRenderScaleAutomatic() && IsMobileResolutionProfile(descriptor.id)) continue;
    if (overrides_.contains(descriptor.id) || !running_values_.contains(descriptor.id)) {
      continue;
    }
    current[descriptor.id] = service_->EffectiveValue(descriptor.id);
  }
  for (SettingId id : PendingRestartRows(running_values_, current, service_->descriptors(),
                                         restart_rows_noted_)) {
    const ApplicationRecord* record = application_ledger_.Find(id);
    if (record && resolution_profiles_queued_.contains(id) &&
        record->phase == ApplyPhase::kQueued) continue;
    if (record && record->phase == ApplyPhase::kQueued) {
      const auto queued_layout = controller_layout_queue_.find(id);
      if (queued_layout != controller_layout_queue_.end() &&
          queued_layout->second.generation == record->generation) continue;
    }
    if (record && (record->boundary == ApplyBoundary::kMenuReturn ||
                   record->boundary == ApplyBoundary::kNextSong) &&
        record->phase == ApplyPhase::kDeferred) continue;
    return true;
  }
  return false;
}

}  // namespace rb_blitz::settings::boot
