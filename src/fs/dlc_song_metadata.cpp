// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// See src/fs/dlc_song_metadata.h.

#include "fs/dlc_song_metadata.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>
#include <vector>

#include <rex/filesystem/file_system_factory.h>
#include <rex/logging/log_category.h>
#include <rex/platform/xbox_file_access.h>
#include <rex/string/path.h>
#include <rex/string/text.h>

namespace rb_blitz::fs {
namespace {

// A detached startup worker can still be winding down during title shutdown.
// Bindings have the same lifetime as the prepared-generation leases.
struct AudioBindings {
  std::mutex mutex;
  std::map<std::filesystem::path, std::shared_ptr<const rex::filesystem::HostFileTail>> streams;
};

AudioBindings& Bindings() {
  static auto* const registry = new AudioBindings;
  return *registry;
}


// Candidates in lookup order. Every metadata node still goes through validation.
constexpr std::string_view kMetadataPaths[] = {
    "songs\\songs.dta", "songs\\songs.dtb", "songs\\gen\\songs.dtb"};

}  // namespace

bool BindStreamedAudio(const std::filesystem::path& package, const std::filesystem::path& source,
                       uint32_t offset) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(source, ec);
  if (ec || offset < 28 || offset >= size || size > 256ull * 1024 * 1024) return false;
  const auto modified = std::filesystem::last_write_time(source, ec);
  if (ec || std::filesystem::canonical(source, ec) != source || ec) return false;
  const auto key = package.parent_path().filename();
  auto file = key;
  file += ".mogg";
  auto tail = std::make_shared<const rex::filesystem::HostFileTail>(
      rex::filesystem::HostFileTail{"songs" / key / file, source, offset, size, modified});
  auto& bindings = Bindings();
  const std::lock_guard lock(bindings.mutex);
  bindings.streams.insert_or_assign(package.lexically_normal(), std::move(tail));
  return true;
}

std::shared_ptr<const rex::filesystem::HostFileTail> StreamedAudio(const std::filesystem::path& package) {
  auto& bindings = Bindings();
  const std::lock_guard lock(bindings.mutex);
  if (bindings.streams.empty()) return {};
  const auto found = bindings.streams.find(package.lexically_normal());
  return found == bindings.streams.end() ? nullptr : found->second;
}

void ValidatedSongMetadata::Remember(std::string_view path, std::vector<uint8_t> bytes) {
  const auto matches = [path](std::string_view other) {
    return rex::string::utf8_equal_case(path, other);
  };
  if (std::ranges::none_of(kMetadataPaths, matches)) return;
  const auto entry = std::ranges::find_if(entries_, [&](const Entry& item) {
    return matches(item.path);
  });
  if (entry == entries_.end()) {
    entries_.push_back({std::string(path), std::move(bytes)});
  } else {
    // The provider resolves paths case insensitively. Keep an empty entry so
    // duplicate spellings always fall back to its own resolution and read.
    entry->bytes = std::vector<uint8_t>{};
  }
}

std::span<const uint8_t> ValidatedSongMetadata::Find(std::string_view exact_path, uint64_t size) const {
  const auto entry = std::ranges::find_if(entries_, [exact_path](const Entry& item) {
    return item.path == exact_path;
  });
  if (entry == entries_.end() || entry->bytes.size() != size) return {};
  return entry->bytes;
}

std::span<const uint8_t> PackageView::ValidatedMetadata(const rex::filesystem::FileStat& entry) const {
  return metadata_ ? metadata_->Find(entry.path, entry.size) : std::span<const uint8_t>{};
}

std::string PackageView::Path(std::string_view relative) const {
  return rex::string::utf8_join_guest_paths(mount_.path, relative);
}

std::unique_ptr<PackageView> MountPackage(const std::string& mount_path,
                                         const std::filesystem::path& package,
                                         std::error_code& ec, bool metadata_scan) {
  ec.clear();
  auto* factory = REX_INTERFACE(rex::filesystem::IFileSystemFactory);
  if (!factory) { ec = std::make_error_code(std::errc::not_supported); return {}; }
  auto files = factory->Create();
  if (!files) { ec = std::make_error_code(std::errc::not_enough_memory); return {}; }
  rex::filesystem::MountEntry mount;
  mount.path = mount_path;
  bool directory = std::filesystem::is_directory(package, ec);
#if REX_PLATFORM_XBOX_UWP
  if (ec) {
    if (const auto info = rex::platform::StatXboxFile(package)) {
      directory = info->directory;
      ec.clear();
    }
  }
#endif
  mount.type = directory
      ? rex::filesystem::ProviderType::kHostDirectory : rex::filesystem::ProviderType::kSTFS;
  if (ec) return {};
  mount.source = package;
  if (metadata_scan && !directory) mount.flags = rex::filesystem::MountFlags::kMetadataScan;
  if (directory) mount.tail = StreamedAudio(package);
  auto nodes = std::make_shared<std::vector<rex::filesystem::MountValidationNode>>();
  auto metadata = directory ? nullptr : std::make_shared<ValidatedSongMetadata>();
  mount.validator = std::make_shared<const rex::filesystem::MountValidator>(
      [nodes, metadata](const rex::filesystem::IMountValidationView& view) -> rex::Result<void> {
        std::string reason;
        if (!IsSafeSongContent(view, &reason, metadata.get()))
          return rex::Err(rex::ErrorCategory::kValidation, std::move(reason));
        const auto records = view.GetNodes();
        nodes->assign(records.begin(), records.end());
        return rex::Ok();
      });
  if (auto mounted = files->Mount(mount); !mounted) {
    ec = std::make_error_code(std::errc::invalid_argument);
    REXLOG_WARN("dlc_song_metadata: cannot mount {}: {}", package.string(), mounted.error().message);
    return {};
  }
  // The publication callback retains only validation policy, not this discovery snapshot.
  mount.flags = rex::filesystem::MountFlags::kNone;
  mount.validator = std::make_shared<const rex::filesystem::MountValidator>(
      [](const rex::filesystem::IMountValidationView& view) -> rex::Result<void> {
        std::string reason;
        return IsSafeSongContent(view, &reason) ? rex::Ok()
            : rex::Err(rex::ErrorCategory::kValidation, std::move(reason));
      });
  return std::make_unique<PackageView>(std::move(files), std::move(mount), std::move(nodes),
                                       std::move(metadata));
}

bool IsSafeSongContent(const rex::filesystem::IMountValidationView& view, std::string* reason,
                       ValidatedSongMetadata* metadata) {
  if (reason) reason->clear();
  if (metadata) *metadata = {};
  ValidatedSongMetadata verified;
  const auto nodes = view.GetNodes();
  if (nodes.empty() || nodes.size() > 100000) {
    if (reason) *reason = nodes.empty() ? "package root cannot be read" : "too many package entries";
    return false;
  }
  for (size_t index = 0; index < nodes.size(); ++index) {
    const auto& info = nodes[index].info;
    const auto name = rex::string::utf8_lower_ascii(info.name);
    if (name != "songs.dta" && name != "songs.dtb") continue;
    if (rex::HasFlags(info.attributes, rex::filesystem::FileAttributes::kDirectory)) continue;
    const auto reject = [&](std::string_view detail) {
      if (reason) *reason = info.path + ": " + std::string(detail);
      return false;
    };
    if (!info.size || info.size > 2 * 1024 * 1024) return reject("empty or oversized metadata");
    std::vector<uint8_t> bytes(static_cast<size_t>(info.size));
    const auto read = view.Read(index, 0, bytes);
    if (!read || *read != bytes.size()) return reject("cannot read metadata completely");
    std::string error;
    if (!shell_music::IsStaticSongMetadata(bytes, name == "songs.dtb", &error)) {
      if (name != "songs.dta" || !shell_music::NormalizeSongDta(bytes, &error)) return reject(error);
      if (!view.SetReadOnlyCopy(index, bytes)) return reject("cannot publish static DTA copy");
      REXLOG_INFO("dlc_song_metadata: using validated static copy of {}", info.path);
    }
    if (metadata) verified.Remember(info.path, std::move(bytes));
  }
  if (metadata) *metadata = std::move(verified);
  return true;
}

std::vector<shell_music::SongMetadata> ReadDeviceSongMetadata(PackageView& package,
                                                             std::vector<uint8_t>* source_bytes) {
  std::string skipped;
  for (const auto path : kMetadataPaths) {
    const auto guest_path = package.Path(path);
    auto entry = package.Files().Stat(guest_path);
    if (!entry || rex::HasFlags(entry->attributes, rex::filesystem::FileAttributes::kDirectory)) {
      if (!skipped.empty()) skipped += "; ";
      skipped += std::string(path) + " is not in the package";
      continue;
    }
    // The bound keeps a mis-sized entry (an STFS entry whose length field came back garbage) from
    // becoming an 80 MiB allocation - a real `songs.dta` for one package is a few kilobytes.
    if (entry->size == 0 || entry->size > 2 * 1024 * 1024) {
      REXLOG_WARN("dlc_song_metadata: {} is present but {} byte(s); skipped", path, entry->size);
      continue;
    }
    auto bytes = package.ValidatedMetadata(*entry);
    std::vector<uint8_t> opened_bytes;
    if (bytes.empty()) {
      auto opened = package.Files().Open(guest_path, {});
      if (!opened) {
        REXLOG_WARN("dlc_song_metadata: {} could not be opened", guest_path);
        continue;
      }
      opened_bytes.resize(static_cast<size_t>(entry->size));
      const auto read = opened->file->Read(opened_bytes, 0);
      if (!read || *read != opened_bytes.size()) {
        REXLOG_WARN("dlc_song_metadata: {} could not be read completely", guest_path);
        continue;
      }
      bytes = opened_bytes;
    }
    std::string error;
    auto songs = shell_music::ReadSongMetadata(bytes, path.ends_with(".dtb"), &error);
    if (!songs.empty()) {
      // A parsed song with an empty field is dropped by `LoadedSongIndex::Add`, which would leave
      // the library declaring nothing and no clue why - name it here instead.
      for (const auto& song : songs) {
        if (song.artist.empty() || song.title.empty()) {
          REXLOG_WARN("dlc_song_metadata: {} entry `{}` has no {}; the Downloaded mark cannot "
                      "use it",
                      path, song.key, song.artist.empty() ? "artist" : "title");
        }
      }
      if (source_bytes) {
        if (opened_bytes.empty()) source_bytes->assign(bytes.begin(), bytes.end());
        else *source_bytes = std::move(opened_bytes);
      }
      return songs;
    }
    if (!error.empty()) {
      REXLOG_WARN("dlc_song_metadata: cannot read {}: {}", path, error);
      continue;
    }
    // A parse that succeeds but declares nothing is the shape question, not a read failure: print
    // the head of the file so the layout can be seen without another instrument.
    std::string head(reinterpret_cast<const char*>(bytes.data()),
                     bytes.size() < 200 ? bytes.size() : 200);
    for (char& c : head) {
      if (c == '\n' || c == '\r' || c == '\t') c = ' ';
      if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) c = '.';
    }
    REXLOG_WARN("dlc_song_metadata: {} parsed but declares no song: {}", path, head);
  }
  if (!skipped.empty()) REXLOG_DEBUG("dlc_song_metadata: {}", skipped);
  return {};
}

}  // namespace rb_blitz::fs
