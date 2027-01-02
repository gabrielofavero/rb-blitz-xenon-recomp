// SPDX-License-Identifier: GPL-2.0-only
#include "library/song_management_runtime.h"

#if defined(RB_BLITZ_XBOX_UWP)
#include "platform/xbox_dlc_path.h"
#endif

#include "localization/catalog.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <map>
#include <span>
#include <utility>

#include <rex/filesystem/file.h>
#include <rex/filesystem/stfs.h>
#include <rex/logging/log_category.h>
#include <rex/string/text.h>

#include "diag/dlc_timing.h"
#include "fs/dlc_song_metadata.h"
#include "hooks/menu_music_package.h"
#include "util/sha256.h"

namespace rb_blitz::library {
namespace {

constexpr uint64_t kMaxChartBytes = 16 * 1024 * 1024;

void AddField(util::Sha256& hash, std::string_view value) {
  hash.Update(std::to_string(value.size()));
  hash.Update(":", 1);
  hash.Update(value);
}

void AddStfsHeader(util::Sha256& hash, const std::filesystem::path& path, std::string& name) {
  std::ifstream file(path, std::ios::binary);
  rex::filesystem::XContentPackageHeader header{};
  auto bytes = std::span(reinterpret_cast<char*>(&header), sizeof(header));
  if (!file.read(bytes.data(), bytes.size())) {
#if defined(RB_BLITZ_XBOX_UWP)
    std::size_t read = 0;
    std::uintmax_t size = 0;
    if (!platform::xbox::ReadXboxDlcPrefix(path, bytes, read, size) || read != bytes.size()) return;
#else
    return;
#endif
  }
  if (!header.header.IsMagicValid()) return;
  name = rex::string::ToUTF8(header.metadata.GetDisplayName(rex::kernel::XLanguage::kEnglish));
  const auto& top_hash = header.metadata.volume_descriptor.stfs.top_hash_table_hash;
  hash.Update(top_hash, sizeof(top_hash));
}

bool AddMembers(util::Sha256& hash, fs::PackageView& package, PackageReadTiming* timing) {
  std::map<std::string, const rex::filesystem::MountValidationNode*, std::less<>> members;
  for (const auto& node : package.Nodes()) {
    if (rex::HasFlags(node.info.attributes, rex::filesystem::FileAttributes::kDirectory)) continue;
    auto path = rex::string::utf8_lower_ascii(node.info.path);
    std::ranges::replace(path, '\\', '/');
    // Guest name lookup cannot distinguish case variants or duplicates.
    if (!members.try_emplace(path, &node).second) return false;
  }
  std::vector<uint8_t> buffer(64 * 1024);
  for (const auto& [name, node] : members) {
    AddField(hash, name);
    AddField(hash, std::to_string(node->info.size));
    if (!name.ends_with(".mid") && !name.ends_with(".mid.edat")) continue;
    if (!node->info.size || node->info.size > kMaxChartBytes) return false;
    const diag::dlc_timing::Timer chart(timing ? &timing->charts : nullptr);
    if (timing) ++timing->chart_opens;
    auto file = package.Files().Open(package.Path(node->info.path), {});
    if (!file) return false;
    for (uint64_t offset = 0; offset < node->info.size;) {
      auto chunk = std::span(buffer).first(static_cast<std::size_t>(
          std::min<uint64_t>(buffer.size(), node->info.size - offset)));
      const auto read = file->file->Read(chunk, offset);
      if (!read || *read != chunk.size()) return false;
      if (timing) timing->chart_bytes += *read;
      hash.Update(chunk.data(), chunk.size());
      offset += chunk.size();
    }
  }
  return true;
}

std::string ComputePackageIdentity(fs::PackageView& view, std::span<const uint8_t> metadata,
                                   std::string& name, PackageReadTiming* timing) {
  if (metadata.empty()) return {};
  // Custom STFS packages can retain their top table hash after a chart edit.
  // The identity includes chart bytes as well as metadata and member layout.
  util::Sha256 hash;
  const bool stfs = view.Mount().type == rex::filesystem::ProviderType::kSTFS;
  AddField(hash, stfs ? "stfs-1" : "extracted-1");
  if (stfs) {
    if (timing) ++timing->header_reopens;
    AddStfsHeader(hash, view.Mount().source, name);
  }
  AddField(hash, std::string_view(reinterpret_cast<const char*>(metadata.data()), metadata.size()));
  if (!AddMembers(hash, view, timing)) return {};
  return util::ToHex(hash.Final());
}

}  // namespace

std::string ReadPackageIdentity(fs::PackageView& view, std::span<const uint8_t> metadata) {
  std::string name;
  return ComputePackageIdentity(view, metadata, name, nullptr);
}

std::optional<Package> ReadPackage(const std::filesystem::path& path, PackageReadTiming* timing,
                                   shell_music::PackageMusicFacts* music) {
  std::error_code ec;
  auto view = [&] {
    const diag::dlc_timing::Timer mount(timing ? &timing->mount : nullptr);
    if (timing) ++timing->package_opens;
    return fs::MountPackage("\\Device\\BlitzSongManagement", path, ec, /*metadata_scan=*/true);
  }();
  if (!view) return std::nullopt;
  std::vector<uint8_t> source_bytes;
  const auto metadata = [&] {
    const diag::dlc_timing::Timer metadata_read(timing ? &timing->metadata : nullptr);
    if (timing) ++timing->metadata_reads;
    return fs::ReadDeviceSongMetadata(*view, &source_bytes);
  }();
  if (music && view->Mount().type == rex::filesystem::ProviderType::kSTFS) {
    music->files = shell_music::FindPackageMusicFiles(*view);
    if (!music->files.streams.empty()) music->metadata = metadata;
  }
  if (metadata.empty()) return std::nullopt;

  Package package;
  package.path = std::filesystem::absolute(path, ec).lexically_normal();
  if (ec) return std::nullopt;
  package.extracted = view->Mount().type != rex::filesystem::ProviderType::kSTFS;
  package.identity = ComputePackageIdentity(*view, source_bytes, package.name, timing);
  if (package.identity.empty()) return std::nullopt;
  if (package.name.empty()) package.name = rex::string::PathToUTF8(path.filename());
  for (char& c : package.name) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = ' ';
  }
  const auto first = package.name.find_first_not_of(' ');
  if (first == std::string::npos) {
    package.name = localization::Text("recomp.library.manage.package_unnamed");
  } else {
    package.name = package.name.substr(first, package.name.find_last_not_of(' ') - first + 1);
  }
  for (const auto& song : metadata) {
    std::string identity = DlcSongIdentity(package.identity, song.key);
    if (identity.empty()) return std::nullopt;
    package.songs.push_back({std::move(identity), song.key, song.title, song.artist, song.stream,
                             song.guest_id});
  }
  return package;
}

void RecordPackageInstall(const std::filesystem::path& path) {
  const auto package = ReadPackage(path);
  std::string error;
  if (!package) error = "package identity could not be read";
  else RecordInstalled(package->identity, &error);
  if (!error.empty()) REXLOG_WARN("song_management: cannot record install of {}: {}",
                                    path.string(), error);
}

}  // namespace rb_blitz::library
