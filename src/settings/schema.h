// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P3 — the native settings schema: which rows exist, in which order, in which category
// and submenu group, where each is persisted, and how a row's choices are filled from a
// capability snapshot. The descriptors themselves are the frozen model (model.h); this
// header adds only the two things the model deliberately does not carry:
//
//   * the storage location (`[general] target`, `[graphics] resolution = [w, h]`, ...), so
//     the store never guesses a key from an id, and
//   * the submenu group token, so the UI can build the tree in the parent plan's §3 order
//     without inventing a second SettingId for each container row.
//
// `choices_source` is frozen as "" | "renderers" | "resolutions" | "provider". P3 adds
// "processor_count", "render_scales", and "menu_rows" for the DLC scan-thread ceiling (§3.1),
// supported render multipliers, and Hide Main Menu row list (§3.3, P10's seam).
// All are resolved in BuildDescriptors; an unknown source leaves the row's static
// choices in place.

#pragma once

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "settings/model.h"

namespace rb_blitz::settings::schema {

// One schema row: the frozen descriptor plus the two P3-only facts above.
struct SchemaRow {
  Descriptor descriptor;
  StorageKey storage;   // empty section when the row is not a settings.toml preference
  std::string group;    // submenu container token; "" = a direct child of its category
  std::string label;    // English fallback for label_key (P5 localizes)
  std::string help;     // English fallback for help_key
};

// A release may change which guest-authored rows and choices it exposes and which value a
// missing or obsolete preference uses. Keep these rules separate from the stable storage IDs.
enum class HostPlatform { kWindows, kLinux, kMacOS, kIOS, kAndroid, kXbox };
constexpr bool IsMobile(HostPlatform platform) {
  return platform == HostPlatform::kIOS || platform == HostPlatform::kAndroid;
}
struct RowRule {
  bool hidden = false;
  bool fixed_default = false;  // an unsupported saved value cannot select another backend
  std::optional<Value> default_value;
  std::optional<std::vector<Choice>> choices;
};
struct ReleaseSettings {
  HostPlatform platform = HostPlatform::kWindows;
  std::string version;
  std::map<SettingId, RowRule> rules;
  bool mobile_preview = false;
  bool rotation_mobile_preview = false;
};
inline bool IsMobile(const ReleaseSettings& release) {
  return release.mobile_preview || IsMobile(release.platform);
}
constexpr bool UsesAdaptiveVideoModes(HostPlatform platform) {
  return IsMobile(platform) || platform == HostPlatform::kXbox;
}
inline bool UsesDeviceRenderScale(const ReleaseSettings& release) {
  return release.mobile_preview || UsesAdaptiveVideoModes(release.platform);
}
inline bool UsesMobileWindowOrientation(const ReleaseSettings& release) {
  return IsMobile(release.platform) || release.rotation_mobile_preview;
}
inline bool UsesWindowOrientation(const ReleaseSettings& release) {
  return release.platform != HostPlatform::kXbox;
}
constexpr bool IsOrientationPreference(SettingId id) {
  return id == SettingId::kOrientation || id == SettingId::kInterfaceOrientation ||
         id == SettingId::kGameplayOrientation;
}

struct VersionRule {
  HostPlatform platform;
  std::string_view version;  // exact release version; "*" applies to every version
  SettingId id;
  RowRule rule;
};

ReleaseSettings SettingsForRelease(HostPlatform platform, std::string_view version,
                                   std::span<const VersionRule> version_rules = {},
                                   bool mobile_preview = false, bool rotation_mobile_preview = false);
// Select before boot creates the settings service; desktop preview keeps native backend rules.
void SetMobilePreviewEnabled(bool enabled, bool rotation_enabled = false);
ReleaseSettings CurrentReleaseSettings();
bool CurrentReleaseUsesMobileWindowOrientation();

// Every row, in the parent plan §3 presentation order. Static for the process lifetime.
const std::vector<SchemaRow>& Rows();

// The row for an id, or nullptr for kUnknown / an id this build does not know.
const SchemaRow* FindRow(SettingId id);

// P11a: the inverse, and the vocabulary the guest channel actually carries. A row is named the way
// the merged screen's own table names it - `<category>.<id>`, e.g. "graphics.vsync" - and the bare
// id ("vsync") is accepted too, because that is what a diagnostic or a host-side caller has.
// kUnknown for a token this build does not describe, so a stale path can never be applied to a row
// that no longer exists.
SettingId IdForToken(std::string_view token);

// P9: the §5.5 application strategy for one id, from the same table BuildDescriptors
// materializes. `kRestart` for an id this build does not know, because an unknown row is never
// applied to the running game.
ApplicationStrategy StrategyOf(SettingId id);

// A fresh descriptor list with capability/provider-dependent choices resolved and the
// availability of provider rows set from `caps.provider`. The returned descriptors are a
// by-value copy, never a reference into the static table.
std::vector<Descriptor> BuildDescriptors(const CapabilitySnapshot& caps,
                                         const ReleaseSettings& release = CurrentReleaseSettings());

// Provider rows seen with a menu-row source rather than a capability source: the caller
// (P10 for Hide Main Menu) supplies the row tokens and labels. `rows` replaces every
// "menu_rows" row's choices; pass an empty vector to leave them empty.
void SetMenuRows(std::vector<Choice> rows);
std::vector<Choice> MenuRows();
// Boot-discovered controller packages. Retail remains available with no package folders.
void SetControllerSchemes(std::vector<Choice> schemes);
std::vector<Choice> ControllerSchemes();

// Parses a stable token into a Value of the descriptor's kind. A kResolution token is
// "WIDTHxHEIGHT"; an enum/string token is the token itself; a kInt token is decimal. False
// when the token is unknown for that kind, so a stale token is refused instead of guessed.
bool ParseTokenToValue(const Descriptor& descriptor, std::string_view token, Value* out);

// The label a token shows by default, or the token itself when the row has no such choice.
std::string LabelForToken(const Descriptor& descriptor, std::string_view token);

}  // namespace rb_blitz::settings::schema
