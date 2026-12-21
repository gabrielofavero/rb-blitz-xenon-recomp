// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The path file and native settings location in src/settings/paths.h. The reader is
// deliberately a thin wrapper over the store's TOML editor: paths.toml is small, but the
// installer and a hand edit both write it, so unknown keys and comments must survive a
// rewrite and a failed write must keep the file it had.

#include "settings/paths.h"
#include "platform/desktop_portable_paths.h"

#include <string>
#include <cstdlib>

#include "settings/store.h"
#include "fs/atomic_file.h"

#if defined(RB_BLITZ_ANDROID)
#include "platform/android_paths.h"
#endif

namespace rb_blitz::settings {

namespace fs = std::filesystem;

NativeUserRoots ResolveNativeUserRoots(const NativePathEnvironment& environment) {
  NativeUserRoots result;
#if defined(__APPLE__)
  if (environment.home.empty()) return result;
  const fs::path library = environment.home / "Library";
  result.data = library / "Application Support" / profile::kProfileDirName;
  result.config = result.data;
  result.cache = library / "Caches" / profile::kProfileDirName;
  result.state = library / "Logs" / profile::kProfileDirName;
#elif defined(__linux__)
  const auto root = [&](const fs::path& configured, const char* fallback) -> fs::path {
    if (configured.is_absolute()) return configured / profile::kProfileDirName;
    return environment.home.empty() ? fs::path{}
                                    : environment.home / fallback / profile::kProfileDirName;
  };
  result.data = root(environment.xdg_data_home, ".local/share");
  result.config = root(environment.xdg_config_home, ".config");
  result.cache = root(environment.xdg_cache_home, ".cache");
  result.state = root(environment.xdg_state_home, ".local/state");
#else
  (void)environment;
#endif
  return result;
}

NativeUserRoots NativeUserRootsFromEnvironment() {
#if defined(RB_BLITZ_ANDROID)
  const auto& paths = rb_blitz::platform::AndroidAppPaths();
  return {paths.user, paths.user, paths.cache, paths.user / "Diagnostics"};
#elif defined(_WIN32)
  return {};
#else
  const auto read = [](const char* name) -> fs::path {
    const char* value = std::getenv(name);
    return value && *value ? fs::path(value) : fs::path{};
  };
  return ResolveNativeUserRoots({read("HOME"), read("XDG_DATA_HOME"),
                                 read("XDG_CONFIG_HOME"), read("XDG_CACHE_HOME"),
                                 read("XDG_STATE_HOME")});
#endif
}

fs::path ResolvePathFile(const fs::path& executable_dir) {
  if (executable_dir.empty()) {
    return {};
  }
  if (const auto data = platform::DesktopPortableData(executable_dir); !data.empty()) {
    return data / kPathFileName;
  }
#if !defined(_WIN32)
  if (!profile::IsPortable(executable_dir)) {
    const fs::path config = NativeUserRootsFromEnvironment().config;
    if (!config.empty()) return config / kPathFileName;
    return {};  // an installed program tree must not become a write fallback
  }
#endif
  return executable_dir / kPathFileName;
}

PathFileResult LoadPathFile(const fs::path& file) {
  PathFileResult result;
  if (file.empty()) return result;
  std::string text;
  bool existed = false;
  if (!ReadFileText(file, &text, &existed)) {
    result.status = PathFileResult::Status::kMalformed;
    result.error = "cannot read " + file.string();
    return result;
  }
  if (!existed) {
    result.status = PathFileResult::Status::kMissing;
    return result;
  }

  bool ok = false;
  std::string error;
  toml::Document doc = toml::Document::Parse(text, &ok, &error);
  if (!ok) {
    result.status = PathFileResult::Status::kMalformed;
    result.error = file.string() + ": " + error;
    return result;
  }

  if (const toml::Item version = doc.Get("", "schema_version"); version.found) {
    int64_t parsed = 0;
    if (!toml::ParseBareInt(version.value, &parsed)) {
      result.status = PathFileResult::Status::kMalformed;
      result.error = file.string() + ": schema_version is not an integer";
      return result;
    }
    if (parsed != kPathSchemaVersion) {
      result.status = PathFileResult::Status::kMalformed;
      result.error = file.string() + ": schema_version " + std::to_string(parsed) +
                     " is not supported";
      return result;
    }
    result.schema_version = static_cast<int32_t>(parsed);
  } else {
    result.status = PathFileResult::Status::kMalformed;
    result.error = file.string() + ": no schema_version";
    return result;
  }

  if (const toml::Item item = doc.Get("paths", "dlc_root"); item.found && item.scalar) {
    result.paths.dlc_root = item.value;
  }
  if (const toml::Item item = doc.Get("paths", "user_data_root"); item.found && item.scalar) {
    result.paths.user_data_root = item.value;
  }

  result.status = PathFileResult::Status::kOk;
  return result;
}

bool SavePathFile(const fs::path& file, const PathEntry& entry, std::string* error) {
  if (file.empty()) {
    if (error) *error = "no path-file location is available";
    return false;
  }
  rb_blitz::fs::FileLock lock;
  if (!lock.Acquire(file, error)) return false;
  std::string text;
  bool existed = false;
  if (!ReadFileText(file, &text, &existed)) {
    if (error != nullptr) {
      *error = "cannot read " + file.string();
    }
    return false;
  }

  bool ok = true;
  std::string parse_error;
  toml::Document doc = toml::Document::Parse(existed ? text : std::string(), &ok, &parse_error);
  if (!ok) {
    if (error != nullptr) {
      *error = file.string() + ": " + parse_error;
    }
    return false;
  }

  doc.SetIfAbsent("", "schema_version", std::to_string(kPathSchemaVersion));
  if (entry.dlc_root.empty()) {
    doc.Erase("paths", "dlc_root");
  } else {
    doc.Set("paths", "dlc_root", toml::RenderLiteral(entry.dlc_root));
  }
  if (entry.user_data_root.empty()) {
    doc.Erase("paths", "user_data_root");
  } else {
    doc.Set("paths", "user_data_root", toml::RenderLiteral(entry.user_data_root));
  }

  if (!doc.dirty()) {
    return true;
  }
  return WriteFileAtomic(file, doc.Render(), error);
}

fs::path ResolvePathValue(const std::string& value, const fs::path& file, const fs::path& fallback) {
  if (value.empty()) {
    return fallback;
  }
  fs::path path = fs::path(std::u8string(value.begin(), value.end()));
  if (path.is_relative() && !file.empty()) {
    path = file.parent_path() / path;
  }
  return path;
}

bool InstalledUltimateSelected(const fs::path& executable_dir) {
  std::string text;
  bool exists = false;
  if (!ReadFileText(executable_dir / "install-manifest.toml", &text, &exists) || !exists)
    return false;
  bool parsed = false;
  const auto manifest = toml::Document::Parse(text, &parsed, nullptr);
  if (!parsed) return false;
  const auto item = manifest.Get("game_data", "ultimate_installed");
  bool installed = false;
  return item.found && item.scalar && item.style == toml::Style::kBare &&
         toml::ParseBareBool(item.value, &installed) && installed;
}

fs::path SettingsFileForProfile(const fs::path& legacy_profile) {
  if (legacy_profile.empty()) {
    return {};
  }
  if (legacy_profile.filename() == rb_blitz::profile::kProfileFileName) {
    return legacy_profile.parent_path() / "settings.toml";
  }
  std::string stem = legacy_profile.stem().string();
  if (stem.empty()) {
    stem = legacy_profile.filename().string();
  }
  return legacy_profile.parent_path() / (stem + ".game-settings.toml");
}

fs::path ResolveSettingsFile(const rb_blitz::profile::ProfilePathInputs& inputs) {
  return SettingsFileForProfile(rb_blitz::profile::ResolveProfilePath(inputs));
}

}  // namespace rb_blitz::settings
