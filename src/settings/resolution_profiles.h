// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "settings/model.h"
#include "settings/capabilities.h"

namespace rb_blitz::settings {

inline std::string ResolutionToken(DisplayMode size) {
  return std::to_string(size.width) + "x" + std::to_string(size.height);
}

inline DisplayMode ProfileResolution(std::string_view token, DisplayMode native) {
  if (token == "native") return native;
  const auto cross = token.find('x');
  if (cross == std::string_view::npos) return {};
  DisplayMode size;
  const auto w = std::from_chars(token.data(), token.data() + cross, size.width);
  const auto h = std::from_chars(token.data() + cross + 1, token.data() + token.size(), size.height);
  if (w.ec != std::errc{} || w.ptr != token.data() + cross || h.ec != std::errc{} ||
      h.ptr != token.data() + token.size() || size.width <= 0 || size.height <= 0) return {};
  return size;
}

inline DisplayMode ProfileDisplayBasis(DisplayMode native, bool force_16_by_9) {
  if (native.width <= 0 || native.height <= 0) native = {1280, 720};
  if (!force_16_by_9) return native;
  const int units = std::max(1, std::min(native.width / 16, native.height / 9));
  return {units * 16, units * 9};
}

// 1206x2622 phone capture, reduced to 201:437. Keep its landscape source
// inside the display; the portrait window is the reciprocal full-height crop.
inline DisplayMode MobilePreviewDisplayBasis(DisplayMode native) {
  if (native.width <= 0 || native.height <= 0) native = {1280, 720};
  const double height = std::min(double(native.height), double(native.width) * 201 / 437);
  return {std::max(1, int32_t(std::lround(height * 437 / 201))),
          std::max(1, int32_t(std::floor(height)))};
}

// Native remains a stable intent across monitor changes. Every lower offer
// preserves the active display basis, with a 720-pixel height floor.
inline std::vector<Choice> ProfileResolutionChoices(DisplayMode native) {
  native = ProfileDisplayBasis(native, false);
  std::vector<Choice> choices{{"native", ResolutionToken(native)}};
  for (const int height : {4320, 2880, 2160, 1800, 1440, 1080, 900, 720}) {
    if (height < native.height) {
      const auto width = static_cast<int32_t>(
          (int64_t(native.width) * height + native.height / 2) / native.height);
      if (width > 0 && width <= native.width) {
        const auto token = ResolutionToken({width, height});
        choices.push_back({token, token});
      }
    }
  }
  return choices;
}

// Retain a saved quality tier when the aspect policy or monitor changes. Width
// is derived from the active basis; stored requests remain available on disk.
inline std::string ReconcileProfileResolutionToken(std::string_view token,
                                                   const std::vector<Choice>& choices) {
  if (token == "native" || choices.empty()) return "native";
  for (const auto& choice : choices) if (choice.token == token) return std::string(token);
  const auto requested = ProfileResolution(token, {});
  if (requested.height <= 0) return "native";
  for (const auto& choice : choices) {
    const auto size = ProfileResolution(choice.label, {});
    if (size.height > 0 && size.height <= requested.height) return choice.token;
  }
  return choices.back().token;
}

// A portrait device displays a full-height crop of the landscape source. Its
// source height must match the device's long edge to retain native pixel density.
inline DisplayMode DeviceProfileSource(DisplayMode native, bool portrait) {
  if (native.width <= 0 || native.height <= 0) return {};
  if (native.width < native.height) std::swap(native.width, native.height);
  if (!portrait) return native;
  return {int32_t((int64_t(native.width) * native.width + native.height / 2) / native.height),
          native.width};
}

inline DisplayMode MobileModeDisplayBasis(DisplayMode native) {
  const auto source = DeviceProfileSource(native, false);
  if (source.height <= 0) return {1280, 720};
  if (source.height >= 720) return source;
  return {int32_t((int64_t(source.width) * 720 + source.height / 2) / source.height), 720};
}

inline int ResolutionProfileDrawScale(DisplayMode native, bool device,
                                      bool interface_portrait, bool gameplay_portrait) {
  if (native.width <= 0 || native.height <= 0) native = {1280, 720};
  if (native.width < native.height) std::swap(native.width, native.height);
  const auto largest = DeviceProfileSource(native, device && (interface_portrait || gameplay_portrait));
  return std::max((largest.width + 1919) / 1920, (largest.height + 719) / 720);
}

// Scale values are source pixel heights, except 10, which retains the saved
// native intent across device/orientation changes. Older 5..9 tenths are read
// compatibly; new wheel choices always store exact heights, including 720.
inline bool IsDeviceRenderScaleValue(int value) {
  return (value >= 5 && value <= 10) || value >= 720;
}

inline DisplayMode DeviceRenderScalePixels(DisplayMode native, bool portrait, int value) {
  auto source = DeviceProfileSource(native, portrait);
  if (source.width <= 0 || source.height <= 0) source = {1280, 720};
  int height = value == 10 ? source.height : value >= 5 && value <= 9
      ? (source.height * value + 5) / 10 : value;
  height = std::clamp(height, std::min(720, source.height), source.height);
  return {std::max(1, int32_t((int64_t(source.width) * height + source.height / 2) / source.height)),
          height};
}

inline std::vector<Choice> DeviceRenderScaleChoices(DisplayMode native, bool portrait) {
  auto source = DeviceProfileSource(native, portrait);
  if (source.width <= 0 || source.height <= 0) source = {1280, 720};
  std::vector<Choice> choices;
  const int floor = std::min(720, source.height);
  for (int step = 0; step < 10; ++step) {
    const int height = floor + int((int64_t(source.height - floor) * step + 4) / 9);
    const bool full = step == 9;
    if (!full && height == source.height) continue;
    const auto token = full ? std::string("10") : std::to_string(height);
    char ratio[32];
    std::snprintf(ratio, sizeof(ratio), "%.3f", double(height) / source.height);
    std::string label = full ? "1.0" : ratio;
    while (label.size() > 3 && label.back() == '0') label.pop_back();
    label += " (" + std::to_string(height) + "p)";
    if (choices.empty() || choices.back().token != token)
      choices.push_back({token, std::move(label)});
    if (floor == source.height) return {{"10", "1.0 (" + std::to_string(source.height) + "p)"}};
  }
  return choices;
}

// The CoreWindow's coordinate space can remain 1080p with a UHD HDMI mode.
// Xbox render presets describe the guest rendering size independently.
inline constexpr DisplayMode kXboxRenderScaleBasis{3840, 2160};

inline std::vector<Choice> XboxRenderScaleChoices() {
  return {{"720", "720p"}, {"1080", "1080p"}, {"1440", "2K"}, {"2160", "4K"}};
}

enum class XboxModel { kSeriesX, kSeriesS, kOneX, kOther };

struct XboxResolutionPolicy {
  int recommended_height;
  int adaptive_ceiling;
};

constexpr XboxResolutionPolicy XboxRenderPolicy(XboxModel model) {
  switch (model) {
    case XboxModel::kSeriesX: return {1440, 2160};
    case XboxModel::kSeriesS: return {1080, 1440};
    case XboxModel::kOneX: return {1080, 1080};
    case XboxModel::kOther: return {720, 1080};
  }
  return {720, 1080};
}

constexpr XboxResolutionPolicy XboxAdaptiveRenderPolicy(XboxModel model, DisplayMode output,
                                                         uint64_t memory_limit_mib) {
  if (memory_limit_mib < 4096) return {720, 720};
  const auto policy = XboxRenderPolicy(model);
  // Series S downsamples into its 1080p CoreWindow even on a 1080p display.
  if (model == XboxModel::kSeriesS && output.height >= 1080) return policy;
  const int ceiling = std::clamp(output.height, 720, policy.adaptive_ceiling);
  return {std::min(policy.recommended_height, ceiling), ceiling};
}

inline int ReconcileXboxRenderScale(int value, DisplayMode legacy_display) {
  const int height = value >= 5 && value <= 10
      ? DeviceRenderScalePixels(legacy_display, false, value).height : value;
  if (height >= 2160) return 2160;
  if (height >= 1440) return 1440;
  if (height >= 1080) return 1080;
  return 720;
}

inline DisplayMode XboxSwapChainSize(DisplayMode hdmi, int render_height) {
  if (hdmi.width >= 3840 && hdmi.height >= 2160 && render_height >= 2160) return {3840, 2160};
  if (hdmi.width >= 2560 && hdmi.height >= 1440 && render_height >= 1440) return {2560, 1440};
  return {};
}

inline int ReconcileDeviceRenderScale(int value, DisplayMode native, bool portrait) {
  if (value == 10) return 10;
  const auto pixels = DeviceRenderScalePixels(native, portrait, value);
  const auto choices = DeviceRenderScaleChoices(native, portrait);
  int selected = std::stoi(choices.front().token);
  for (const auto& choice : choices) {
    const int candidate = std::stoi(choice.token);
    if (DeviceRenderScalePixels(native, portrait, candidate).height <= pixels.height)
      selected = candidate;
  }
  return selected;
}

// Unknown devices begin at the 720 source-height floor. A recorded sustainable
// size may select a higher wheel stop; display dimensions alone prove no speed.
inline int RecommendedDeviceRenderScale(DisplayMode native, bool portrait, DisplayMode sustainable) {
  const auto choices = DeviceRenderScaleChoices(native, portrait);
  if (sustainable.width <= 0 || sustainable.height <= 0) return std::stoi(choices.front().token);
  const auto source = DeviceProfileSource(native, portrait);
  if (source.width <= 0 || source.height <= 0) return std::stoi(choices.front().token);
  const auto height = std::min(sustainable.height,
      int32_t(int64_t(sustainable.width) * source.height / source.width));
  return ReconcileDeviceRenderScale(height, native, portrait);
}

inline std::string RecommendedProfileResolution(const std::vector<Choice>& choices,
                                                DisplayMode sustainable) {
  if (sustainable.width > 0 && sustainable.height > 0)
    for (const auto& choice : choices) {
      const auto pixels = ProfileResolution(choice.label, {});
      if (pixels.width <= sustainable.width && pixels.height <= sustainable.height) return choice.token;
    }
  return choices.back().token;
}

inline int SelectedResolutionProfileDrawScale(DisplayMode interface_pixels, DisplayMode gameplay_pixels) {
  const auto scale = [](DisplayMode pixels) {
    return std::max((pixels.width + 1919) / 1920, (pixels.height + 719) / 720);
  };
  return std::max(1, std::max(scale(interface_pixels), scale(gameplay_pixels)));
}

// Desktop tiers preserve the chosen aspect and never exceed the selected ceiling.
inline std::vector<int> DesktopResolutionTiers(DisplayMode ceiling) {
  if (ceiling.height <= 720) return {std::max(1, ceiling.height)};
  std::vector<int> tiers{720};
  for (int height = 810; height < ceiling.height; height += 90) tiers.push_back(height);
  tiers.push_back(ceiling.height);
  return tiers;
}

inline DisplayMode DesktopResolutionAtTier(DisplayMode ceiling, int tier) {
  if (ceiling.width <= 0 || ceiling.height <= 0) return {};
  const int height = std::clamp(tier, std::min(720, ceiling.height), ceiling.height);
  return {int32_t((int64_t(ceiling.width) * height + ceiling.height / 2) / ceiling.height), height};
}

inline bool IsMobileResolutionProfile(SettingId id) {
  return id == SettingId::kInterfaceRenderScale || id == SettingId::kGameplayRenderScale;
}

inline bool IsResolutionProfile(SettingId id) {
  return id == SettingId::kInterfaceResolution || id == SettingId::kGameplayResolution ||
         IsMobileResolutionProfile(id);
}

inline bool IsDesktopDisplaySetting(SettingId id) {
  return id == SettingId::kForce16By9;
}

// Recovery changes the effective profiles, preserving editable saved requests.
// Both contexts start conservatively so their first draw cannot undo recovery.
inline void AddSafeResolutionProfiles(std::map<SettingId, Value>& values, DisplayMode native) {
  Value desktop;
  desktop.kind = ValueKind::kEnum;
  desktop.text = ProfileResolutionChoices(native).back().token;
  values[SettingId::kInterfaceResolution] = desktop;
  values[SettingId::kGameplayResolution] = desktop;
  Value mobile;
  mobile.kind = ValueKind::kInt;
  mobile.integer = 720;
  values[SettingId::kInterfaceRenderScale] = mobile;
  values[SettingId::kGameplayRenderScale] = mobile;
}

// The backend multiplier stays fixed for the life of its texture/render caches.
// Change guest allocations underneath it. Tiling boundaries are aligned separately
// from the visible width, so a native ultrawide size keeps its aspect.
inline GuestScreenPlan ProfileGuestFrame(DisplayMode pixels, int scale) {
  if (scale < 1 || scale > 7 || pixels.width <= 0 || pixels.height <= 0) return {};
  if (pixels.width < pixels.height) std::swap(pixels.width, pixels.height);
  const int width = std::max(1, (pixels.width + scale / 2) / scale);
  const int height = std::max(1, (pixels.height + scale / 2) / scale);
  if (width > 1920 || height > 720) return {};
  return {true, {width, height}, scale};
}

inline int ProfileTileExtent(int extent) { return ((extent + 63) / 64) * 32; }
}  // namespace rb_blitz::settings
