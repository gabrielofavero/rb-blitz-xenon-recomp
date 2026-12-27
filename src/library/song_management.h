// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "fs/dlc_folder_snapshot.h"
#include "library/song_versions.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::library {

struct Song {
  std::string identity;
  std::string key;
  std::string title;
  std::string artist;
  std::string stream;
  int32_t guest_id = 0;
};

struct Package {
  std::string identity;
  std::string name;
  std::filesystem::path path;
  std::vector<Song> songs;
  std::string native_name;
  std::filesystem::path original_folder;
  std::shared_ptr<const fs::DlcFolderSnapshot> original_snapshot;
  bool extracted = false;
};

struct SongSource {
  Song song;
  std::shared_ptr<const Package> package;
};

enum class HideReason { kManual, kLoadFailure };

struct PackageDates {
  int64_t first_seen = 0;  // UTC seconds since the Unix epoch
  int64_t installed = 0;   // zero until a verified install commits
};

std::string BuiltInSongIdentity(std::string_view content_family, std::string_view key);
std::string DlcSongIdentity(std::string_view package_identity, std::string_view key);

bool InitializeState(const std::filesystem::path& user_data_root, std::string* error = nullptr);
bool Hide(std::string_view identity, HideReason reason, std::string* error = nullptr);
bool Unhide(std::string_view identity, std::string* error = nullptr);
bool UnhideAll(std::string* error = nullptr);
std::size_t HiddenCount();
bool IsHidden(std::string_view identity);
std::optional<PackageDates> Dates(std::string_view package_identity);
bool RecordInstalled(std::string_view package_identity, std::string* error = nullptr);
std::string FormatDate(int64_t utc_seconds, std::string_view format);

// Publication takes parsed metadata from the existing discovery worker. Each
// lookup uses one immutable catalog, including when a refresh replaces it.
void SetBuiltInSongs(std::string_view content_family, std::vector<Song> songs);
bool ObservePackages(std::span<const Package> packages, std::string* error = nullptr);
void PublishPackages(std::vector<Package> packages);
void InvalidateCatalog();
void ForgetPackage(const std::filesystem::path& path, uint64_t deletion_revision);
void ClearDeletedSongs(uint64_t discovered_revision);
bool HasDeletedSongs();
bool IsDeletedSong(std::string_view key, int32_t guest_id, std::string_view native_content_name);
bool CatalogReady();
bool IsCataloguedPackage(const std::filesystem::path& path, std::string_view identity);
std::shared_ptr<const Package> FindCataloguedPackage(const std::filesystem::path& path);
uint64_t CatalogGeneration();
uint64_t VisibilityGeneration();

// A colliding short name can require the guest's mounted-content name.
bool HasSongVersions();
std::optional<SongVersion> FindSongVersion(std::string_view key, int32_t guest_id, bool on_disc,
                                          std::string_view native_name = {}, bool* ambiguous = nullptr);

std::vector<SongSource> ResolveSong(std::string_view key, int32_t guest_id = 0,
                                   std::optional<bool> on_disc = std::nullopt,
                                   std::string_view native_content_name = {});
std::vector<SongSource> ResolveOffer(std::string_view artist, std::string_view title);
bool IsSongHidden(std::string_view key, int32_t guest_id = 0,
                  std::optional<bool> on_disc = std::nullopt,
                  std::string_view native_content_name = {});
bool IsHiddenSong(std::string_view key, const std::filesystem::path& package_path);

}  // namespace rb_blitz::library
