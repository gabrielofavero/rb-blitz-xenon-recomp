// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <bit>
#include <fstream>

#include "fs/atomic_file.h"
#include "input/touch_controls.h"
#include "localization/catalog.h"
#include "platform/android_paths.h"
#include "settings/menu_payload.h"
#include "ui/menu_options.h"
#include "ui/settings_screen.h"

namespace rb_blitz::settings::android_menu_cache {

inline constexpr std::string_view kMagic = "rb-blitz-android-menu-v5";
inline constexpr size_t kMaxCacheBytes = 32 * 1024 * 1024;
inline constexpr uint32_t kMaxEntries = 512;
using Dependencies = std::map<std::string, std::string>;

class Writer {
 public:
  void Add(uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) bytes_.push_back(static_cast<char>(value >> shift));
  }
  void Add(bool value) { Add(uint32_t(value)); }
  void Add(float value) { Add(std::bit_cast<uint32_t>(value)); }
  void Add(std::string_view value) {
    Add(static_cast<uint32_t>(value.size()));
    bytes_.append(value);
  }
  void Add(const std::vector<uint8_t>& value) {
    Add(std::string_view(reinterpret_cast<const char*>(value.data()), value.size()));
  }
  template <typename A, typename B>
  void Add(const std::pair<A, B>& value) { Add(value.first); Add(value.second); }
  template <typename T>
  void Add(const std::vector<T>& values) { AddSequence(values); }
  template <typename T>
  void Add(const std::set<T>& values) { AddSequence(values); }
  template <typename K, typename V>
  void Add(const std::map<K, V>& values) { AddSequence(values); }
  const std::string& bytes() const { return bytes_; }

 private:
  template <typename Range>
  void AddSequence(const Range& values) {
    Add(static_cast<uint32_t>(values.size()));
    for (const auto& value : values) Add(value);
  }
  std::string bytes_;
};

class Reader {
 public:
  explicit Reader(std::string_view bytes) : bytes_(bytes) {}

  bool Read(uint32_t* value) {
    if (bytes_.size() < sizeof(*value)) return false;
    *value = 0;
    for (unsigned index = 0; index < sizeof(*value); ++index) {
      *value |= uint32_t(static_cast<uint8_t>(bytes_[index])) << (index * 8);
    }
    bytes_.remove_prefix(sizeof(*value));
    return true;
  }

  bool Read(std::string_view* value) {
    uint32_t size = 0;
    if (!Read(&size) || size > bytes_.size()) return false;
    *value = bytes_.substr(0, size);
    bytes_.remove_prefix(size);
    return true;
  }

  bool empty() const { return bytes_.empty(); }

 private:
  std::string_view bytes_;
};

inline std::string Digest(std::string_view bytes) {
  uint8_t digest[20];
  menu_options::Sha1Digest(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), digest);
  return {reinterpret_cast<const char*>(digest), sizeof(digest)};
}

inline std::string Digest(const std::vector<uint8_t>& bytes) {
  return Digest(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

inline bool ReadBounded(const std::filesystem::path& path, size_t limit, std::string* bytes) {
  std::error_code ec;
  if (std::filesystem::symlink_status(path, ec).type() != std::filesystem::file_type::regular || ec)
    return false;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || !size || size > limit) return false;
  std::ifstream file(path, std::ios::binary);
  bytes->resize(static_cast<size_t>(size));
  return file.read(bytes->data(), static_cast<std::streamsize>(bytes->size())) &&
      file.peek() == std::char_traits<char>::eof();
}

inline std::string Key(const std::vector<std::string>& locales, bool merge_provider,
                       bool refresh_row_active, const std::vector<std::string>& hidden_rows,
                       bool skip_startup_logos, bool portrait_interface,
                       bool skip_offline_prompts, bool portrait_gameplay,
                       bool rename_ultimate_settings) {
  std::string revision;
  if (!ReadBounded(platform::AndroidAppPaths().resources / ".apk-version", 32, &revision))
    return {};
  Writer key;
  key.Add(revision);
  key.Add(localization::ActiveLocale());
  key.Add(locales);
  key.Add(merge_provider);
  key.Add(refresh_row_active);
  key.Add(hidden_rows);
  key.Add(skip_startup_logos);
  key.Add(portrait_interface);
  key.Add(skip_offline_prompts);
  key.Add(portrait_gameplay);
  key.Add(rename_ultimate_settings);
  key.Add(input::touch::PreviewEnabled());

  // The builder reads the effective configuration in addition to its explicit arguments.
  const auto& config = ui::screen::CurrentMenuConfiguration();
  key.Add(config.choices);
  key.Add(config.hidden);
  key.Add(config.disabled);
  key.Add(config.availability);
  key.Add(config.menu_rows);
  key.Add(config.boot_booleans);
  key.Add(config.play_current_song);
  key.Add(config.background_music_navigation);
  key.Add(config.menu_music_songs);
  key.Add(config.download_content_row);
  key.Add(config.menu_refresh_trial);
  key.Add(config.four_by_three);
  key.Add(config.portrait_aspect);
  key.Add(config.trial_mode);
  key.Add(config.offline_powerups_eligible);
  key.Add(config.manual_restart);
  key.Add(config.mobile_video_modes);
  key.Add(config.video_vsync);
  key.Add(config.mobile_window_orientation);
  key.Add(config.native_results_screenshots);
  key.Add(config.render_scales_in_display);
  key.Add(config.desktop_dynamic_resolution);
  key.Add(config.controller_layout_enabled);
  key.Add(config.refresh_row_on);
  key.Add(config.rhythmverse_row);
  key.Add(config.rhythmverse_hidden_at_boot);
  key.Add(config.show_messages);
  key.Add(config.show_recommendations);
  key.Add(config.store_local_server_root);
  key.Add(config.has_dlc_library);
  return Digest(key.bytes());
}

inline bool Load(const std::filesystem::path& path, std::string_view key,
                 const RecordReader& read, MenuRecords* records, MenuRefreshRoutes* routes,
                 std::vector<std::string>* notes) {
  std::string file;
  if (!ReadBounded(path, kMaxCacheBytes, &file) || file.size() <= 20) return false;
  const std::string_view bytes(file);
  const auto payload = bytes.substr(0, bytes.size() - 20);
  if (Digest(payload) != bytes.substr(payload.size())) return false;

  Reader reader(payload);
  std::string_view value;
  uint32_t route_bits = 0;
  uint32_t count = 0;
  if (!reader.Read(&value) || value != kMagic || !reader.Read(&value) || value != key ||
      !reader.Read(&route_bits) || route_bits > 3 || !reader.Read(&count) || count > kMaxEntries)
    return false;

  std::vector<std::string> cached_notes;
  for (uint32_t index = 0; index < count; ++index) {
    if (!reader.Read(&value) || value.size() > 4096) return false;
    cached_notes.emplace_back(value);
  }

  // Re-read the actual archive inputs through the current VFS, including optional misses.
  if (!reader.Read(&count) || count == 0 || count > kMaxEntries) return false;
  for (uint32_t index = 0; index < count; ++index) {
    std::string_view source, digest;
    if (!reader.Read(&source) || source.empty() || source.size() > 512 ||
        !reader.Read(&digest) || (!digest.empty() && digest.size() != 20)) return false;
    std::vector<uint8_t> original;
    std::string why;
    const bool found = read(std::string(source), &original, &why);
    if (found != !digest.empty() || (found && Digest(original) != digest)) return false;
  }

  if (!reader.Read(&count) || count == 0 || count > kMaxEntries) return false;
  MenuRecords cached_records;
  for (uint32_t index = 0; index < count; ++index) {
    std::string_view name, record;
    if (!reader.Read(&name) || name.empty() || name.size() > 512 ||
        !reader.Read(&record) || record.empty() ||
        !cached_records.emplace(name, std::vector<uint8_t>(record.begin(), record.end())).second)
      return false;
  }
  if (!reader.empty()) return false;
  *records = std::move(cached_records);
  *routes = {(route_bits & 1) != 0, (route_bits & 2) != 0};
  *notes = std::move(cached_notes);
  return true;
}

inline bool Save(const std::filesystem::path& path, std::string_view key,
                 const Dependencies& dependencies, const MenuRecords& records,
                 MenuRefreshRoutes routes, const std::vector<std::string>& notes, std::string* error) {
  if (dependencies.size() > kMaxEntries || records.size() > kMaxEntries ||
      notes.size() > kMaxEntries) return false;
  Writer writer;
  writer.Add(kMagic);
  writer.Add(key);
  writer.Add(uint32_t(routes.rows) | (uint32_t(routes.headers) << 1));
  writer.Add(notes);
  writer.Add(dependencies);
  writer.Add(static_cast<uint32_t>(records.size()));
  for (const auto& entry : records) {
    if (writer.bytes().size() + entry.first.size() + entry.second.size() + 28 >
        kMaxCacheBytes) return false;
    writer.Add(entry);
  }
  return fs::WriteAtomic(path, writer.bytes() + Digest(writer.bytes()), error);
}

}  // namespace rb_blitz::settings::android_menu_cache
