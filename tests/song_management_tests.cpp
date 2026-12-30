// SPDX-License-Identifier: GPL-2.0-only
#include "library/song_management.h"

#include "library/song_catalog_cache.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>

#include "util/sha256.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

namespace fs = std::filesystem;
namespace library = rb_blitz::library;
int failures = 0;

void Check(bool pass, const char* description) {
  if (pass) return;
  ++failures;
  std::cerr << "FAIL: " << description << '\n';
}

library::Song MakeSong(std::string_view package, std::string key, int32_t guest_id) {
  auto identity = library::DlcSongIdentity(package, key);
  return {std::move(identity), std::move(key), "A Title", "An Artist", "songs/stream", guest_id};
}

std::string Read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void TestSongVersions() {
  std::vector<library::Song> songs;
  const auto add = [&](const char* title, const char* artist) {
    const auto key = std::to_string(songs.size());
    songs.push_back({key, key, title, artist, {}});
  };
  add("Two Faced (RB3 Version)", "LINKIN PARK");
  add("Two Faced", "Linkin Park");
  add("Two Faced - Live", "Linkin Park");
  add("Two Faced", "Different Band");
  add("Long Fom Style", "Another Artist");
  add("Long Form Style", "Another Artist");
  add("Long Form Style Part II", "Another Artist");
  add("Long Form Style Part IV", "Another Artist");
  add("Same Song [Acoustic]", "A & B feat. Alice");
  add("Same Song", "A and B");
  add("Same Song (feat. Bob)", "A and B");
  add("Caf\xc3\xa9", "Fran\xc3\xa7ois");
  add("CAFE", "Francois");
  add("Only Here", "Unknown Artist");
  add("Only Here (Live)", "Unknown Artist");
  std::vector<const library::Song*> input;
  for (const auto& song : songs) input.push_back(&song);
  const auto index = library::IndexSongVersions(input);
  const auto grouped = [&](size_t a, size_t b) {
    const auto first = index.find(songs[a].identity);
    const auto second = index.find(songs[b].identity);
    return first != index.end() && second != index.end() && first->second.group == second->second.group;
  };
  Check(grouped(0, 1) && grouped(1, 2), "release suffixes and case join the base song");
  Check(index.contains("1") && index.at("1").preference == 0, "the unsuffixed title leads the group");
  Check(!index.contains("3"), "same titles by different artists stay separate");
  Check(grouped(4, 5), "long titles allow a single missing character");
  Check(!index.contains("6") && !index.contains("7"), "different numbered parts stay separate");
  Check(!grouped(8, 10), "missing credits cannot bridge distinct featured artists");
  Check(grouped(11, 12), "accented metadata matches the equivalent spelling");
  Check(!index.contains("13") && !index.contains("14"), "unknown artists are ignored");
}

void TestCatalogRevisions(const fs::path& root, library::Package package,
                          library::PackageFileStamp stamp) {
  using Catalog = library::SongCatalogCache;
  const auto path = root / "song-catalog-revisions.cache";
  Catalog old_writer;
  std::optional<Catalog::FileRevision> missing_revision;
  Check(!old_writer.Load(path, &missing_revision) && Catalog::MatchesRevision(path, missing_revision),
        "a writer can publish when the cache is still absent");

  std::string error;
  old_writer.Add(stamp, package);
  Check(old_writer.Save(path, &error), "write the original catalog generation");
  std::optional<Catalog::FileRevision> old_revision;
  Check(old_writer.Load(path, &old_revision) && Catalog::MatchesRevision(path, old_revision),
        "a writer can publish if the loaded generation is still current");

  const auto deep_revision = Catalog::Invalidate(path, &error);
  Catalog deep_writer;
  std::optional<Catalog::FileRevision> observed_revision;
  Check(!deep_writer.Load(path, &observed_revision) && deep_revision == observed_revision &&
            Catalog::MatchesRevision(path, deep_revision),
        "a deep invalidation leaves a usable revision marker with no reusable records");
  Check(!Catalog::MatchesRevision(path, old_revision) && !Catalog::MatchesRevision(path, missing_revision),
        "an older writer cannot replace the deep invalidation marker");

  package.songs.front().title = "B Title";
  deep_writer.Add(stamp, package);
  Check(deep_writer.Save(path, &error) && !Catalog::MatchesRevision(path, old_revision) &&
            !Catalog::MatchesRevision(path, deep_revision),
        "a completed deep replacement with unchanged file stamps supersedes both writers");
  const bool loaded_replacement = old_writer.Load(path);
  const auto replacement = old_writer.Find(package.path, stamp);
  Check(loaded_replacement && replacement && replacement->songs.front().title == "B Title",
        "the next launch reads the deep replacement");
}

}  // namespace

int main() {
  TestSongVersions();
  const auto root = fs::temp_directory_path() / ("rbbz-song-management-" + std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count()));
  const auto state = root / "song_management.json";
  const auto digest = rb_blitz::util::HashHex("original charts");
  const auto alternate = rb_blitz::util::HashHex("alternate charts");
  const auto built_in = library::BuiltInSongIdentity("blitz-base", "same_key");
  const auto first = MakeSong(digest, "same_key", 100);
  const auto second = MakeSong(digest, "other_key", 101);
  const auto conflicting = MakeSong(alternate, "same_key", 102);
  library::Package pack{digest, "Package", root / "pack", {first, second}, "flat_alias"};
  library::Package different{alternate, "Alternate", root / "alternate", {conflicting}, "alternate"};
  std::string error;

  const auto catalog_path = root / "xbox-song-catalog.cache";
  const library::PackageFileStamp stamp{1024, 0x01DC000000123456};
  library::SongCatalogCache catalog;
  Check(!catalog.Load(catalog_path), "an absent catalog is cold");
  auto legacy_metadata = pack;
  legacy_metadata.songs.back().title = "Caf\xE9";
  catalog.Add(stamp, legacy_metadata);
  auto prepared = different;
  prepared.original_folder = root / "source";
  catalog.Add(stamp, prepared);
  Check(catalog.Size() == 1 && catalog.Save(catalog_path, &error),
        "write only validated regular STFS package records");
  {
    library::SongCatalogCache indexed;
    auto generation = different;
    generation.extracted = true;
    indexed.Add(stamp, generation);
    Check(indexed.Size() == 0, "ordinary extracted folders have no generation stamp");
    indexed.Add(stamp, generation, true);
    const auto path = root / "prepared.cache";
    library::SongCatalogCache warm;
    Check(indexed.Save(path, &error) && warm.Load(path) &&
              warm.Find(generation.path, stamp).has_value() &&
              !warm.Find(generation.path, {stamp.size, stamp.write_time + 1}),
          "prepared song metadata is reusable only under its live generation stamp");
  }
  TestCatalogRevisions(root, pack, stamp);
  library::SongCatalogCache next_launch;
  Check(next_launch.Load(catalog_path), "an independent launch loads the written catalog");
  const auto reused = next_launch.Find(pack.path, stamp);
  Check(reused && reused->path == pack.path && reused->identity == digest &&
        reused->name == pack.name && reused->native_name.empty() && reused->songs.size() == 2 &&
        reused->songs.front().identity == first.identity && reused->songs.front().key == first.key &&
        reused->songs.front().title == first.title && reused->songs.front().artist == first.artist &&
        reused->songs.front().stream == first.stream &&
        reused->songs.back().guest_id == second.guest_id &&
        reused->songs.back().title == legacy_metadata.songs.back().title,
        "warm STFS records retain identities and metadata and source their alias from live discovery");
  Check(!next_launch.Find(pack.path, {stamp.size + 1, stamp.write_time}) &&
        !next_launch.Find(pack.path, {stamp.size, stamp.write_time + 1}) &&
        !next_launch.Find(root / "moved", stamp) && !next_launch.Find(prepared.path, stamp),
        "size, write time, source path and supported source layout bound cache reuse");
  Check(!library::ReadRegularPackageStamp(root) && !library::ReadRegularPackageStamp(pack.path),
        "package stamps exclude directories and unavailable sources");
  {
    std::ofstream fixture(pack.path, std::ios::binary);
    fixture << "synthetic package";
  }
  const auto file_stamp = library::ReadRegularPackageStamp(pack.path);
  Check(file_stamp && file_stamp->size == 17, "a regular package has a reusable native file stamp");
  if (file_stamp) {
    catalog.Add(*file_stamp, pack);
    Check(catalog.Find(pack.path, *file_stamp).has_value(), "an unchanged package is reusable");
    fs::last_write_time(pack.path, fs::last_write_time(pack.path) + std::chrono::hours(1));
    const auto changed_time = library::ReadRegularPackageStamp(pack.path);
    Check(changed_time && changed_time->size == file_stamp->size &&
              !catalog.Find(pack.path, *changed_time),
          "a same-size package edit with a new modification time misses the cache");
    fs::resize_file(pack.path, 0);
    Check(!library::ReadRegularPackageStamp(pack.path), "an empty replacement has no reusable stamp");
  }
  {
    auto damaged = Read(catalog_path);
    if (!damaged.empty()) damaged.back() = ' ';
    std::ofstream out(catalog_path, std::ios::binary | std::ios::trunc);
    out << damaged;
  }
  Check(!next_launch.Load(catalog_path) && !next_launch.Find(pack.path, stamp),
        "failed integrity validation clears previously loaded records");
  error.clear();

  Check(library::InitializeState(root, &error), "load defaults before any writes");
  Check(library::HiddenCount() == 0 && !fs::exists(state), "missing state stays absent until a mutation");
  Check(library::Hide(built_in, library::HideReason::kLoadFailure, &error),
        "an exact recovery identity can hide before publication");
  library::SetBuiltInSongs("blitz-base", {MakeSong({}, "same_key", 100)});
  Check(library::IsSongHidden("same_key", 100, true), "built-in hide reaches registry lookup");

  Check(library::ObservePackages(std::vector{pack, different}, &error), "record initial discovery");
  library::PublishPackages({pack, different});
  const auto initial = library::Dates(digest);
  Check(initial && initial->first_seen > 0 && initial->installed == 0,
        "an observed package has only a first-seen date");
  Check(library::CatalogReady() && library::IsCataloguedPackage(pack.path, digest),
        "publication authorizes only current catalogued path and identity");
  Check(!library::IsCataloguedPackage(pack.path, alternate), "a different chart identity is refused");
  Check(library::ResolveSong("same_key").size() == 3, "source lookup retains ambiguous candidates");
  Check(library::ResolveSong("same_key", 100, false).size() == 1, "guest ID and on-disc bit resolve exact DLC");
  Check(library::ResolveSong({}, 101).size() == 1, "native integer ID resolves a registered member");
  Check(library::ResolveOffer("an artist", "a title").size() == 3, "offer exposes all exact metadata matches");
  Check(!library::IsSongHidden("same_key"), "an ambiguous lookup does not hide a different source");
  const auto before_hide = library::VisibilityGeneration();
  Check(library::Hide(first.identity, library::HideReason::kManual, &error), "hide one DLC member");
  Check(library::VisibilityGeneration() > before_hide, "new hide changes the visibility generation");
  Check(library::IsHiddenSong(first.key, pack.path) && !library::IsHiddenSong(second.key, pack.path),
        "package path lookup hides only the chosen member");
  Check(!library::IsHiddenSong(first.key, different.path), "a different chart does not inherit the hide");
  Check(library::IsSongHidden("same_key", 100, false) && !library::IsSongHidden("same_key", 102, false),
        "duplicate guest keys preserve different ID visibility");
  const auto after_hide = library::VisibilityGeneration();
  const auto original = Read(state);
  Check(library::Hide(first.identity, library::HideReason::kLoadFailure, &error) &&
        library::VisibilityGeneration() == after_hide && Read(state) == original,
        "subsequent hides preserve the existing date and reason");

  auto same_guest_id = different;
  same_guest_id.songs.front().guest_id = first.guest_id;
  library::PublishPackages({pack, same_guest_id});
  const auto exact_alias = library::ResolveSong(first.key, first.guest_id, false, "flat_alias");
  Check(exact_alias.size() == 1 && exact_alias.front().package->path == pack.path,
        "the native content alias disambiguates otherwise identical guest IDs and keys");
  Check(library::IsSongHidden(first.key, first.guest_id, false, "flat_alias") &&
        !library::IsSongHidden(first.key, first.guest_id, false, "alternate"),
        "native content alias makes visibility source-specific for duplicate guest IDs and keys");
  Check(library::ResolveSong(first.key, first.guest_id, false, "unknown_alias").size() == 2 &&
        !library::IsSongHidden(first.key, first.guest_id, false, "unknown_alias"),
        "an unknown content alias leaves source ambiguity intact");

  library::InvalidateCatalog();
  Check(!library::IsCataloguedPackage(pack.path, digest), "incomplete generation refuses delete scope");
  const auto old_path = pack.path;
  pack.path = root / "renamed";
  Check(library::ObservePackages(std::vector{pack, different}, &error), "reconcile renamed package");
  library::PublishPackages({pack, different});
  Check(library::IsHiddenSong(first.key, pack.path) && !library::IsCataloguedPackage(old_path, digest),
        "move retains hide and replaces the exact locator");
  Check(library::RecordInstalled(digest, &error), "record verified install");
  const auto installed = library::Dates(digest);
  Check(installed && initial && installed->first_seen == initial->first_seen &&
        installed->installed >= installed->first_seen &&
        !library::FormatDate(installed->installed, "%d/%m/%Y").empty(),
        "verified install preserves first seen and supplies a displayable install date");
  std::tm local_date{};
  local_date.tm_year = 126;
  local_date.tm_mon = 11;
  local_date.tm_mday = 5;
  local_date.tm_hour = 12;
  local_date.tm_isdst = -1;
  const auto timestamp = std::mktime(&local_date);
  Check(library::FormatDate(timestamp, "%d/%m/%Y") == "05/12/2026" &&
        library::FormatDate(timestamp, "%m/%d/%Y") == "12/05/2026" &&
        library::FormatDate(timestamp, "%d.%m.%Y") == "05.12.2026" &&
        library::FormatDate(0, "%d/%m/%Y").empty(),
        "the selected date pattern controls ordering and separators independently of the host locale");
  library::PublishPackages({pack, same_guest_id});
  library::ForgetPackage(pack.path, 2);
  Check(!library::IsCataloguedPackage(pack.path, digest) && library::Dates(digest).has_value(),
        "removal keeps dates for reinstall");
  Check(library::IsDeletedSong(first.key, first.guest_id, "flat_alias") &&
        library::IsDeletedSong(second.key, second.guest_id, "") &&
        !library::IsDeletedSong(first.key, first.guest_id, "alternate") &&
        !library::IsDeletedSong(first.key, conflicting.guest_id, ""),
        "removed package members are filtered while a surviving chart stays available");
  Check(!library::IsHidden(second.identity) && library::HiddenCount() == 2,
        "deletion does not change persistent hides");
  library::ClearDeletedSongs(1);
  Check(library::HasDeletedSongs(), "an older discovery cannot clear a later removal");
  library::PublishPackages({pack, same_guest_id});
  library::ClearDeletedSongs(2);
  Check(!library::HasDeletedSongs() && !library::IsDeletedSong(second.key, second.guest_id, ""),
        "native discovery retires the stale-row filter, allowing a reinstalled song");

  Check(library::InitializeState(root / "absent", &error) && library::HiddenCount() == 0,
        "a different user profile root has independent hidden identities");
  Check(library::InitializeState(root, &error) && library::HiddenCount() == 2 &&
        library::IsHidden(first.identity), "persisted identities survive a reload");
  const auto valid_state = Read(state);
#if defined(_WIN32)
  const auto blocked = CreateFileW(state.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  Check(blocked != INVALID_HANDLE_VALUE, "hold existing state open without delete sharing");
  if (blocked != INVALID_HANDLE_VALUE) {
    Check(!library::Hide(second.identity, library::HideReason::kManual, &error) && !error.empty() &&
          !library::IsHidden(second.identity) && Read(state) == valid_state,
          "a failed atomic replacement retains the state on disk and in memory");
    const auto before_failed_unhide = library::VisibilityGeneration();
    Check(!library::Unhide(first.identity, &error) && !error.empty() &&
          library::IsHidden(first.identity) && Read(state) == valid_state &&
          library::VisibilityGeneration() == before_failed_unhide,
          "a failed unhide preserves the hide record and published visibility");
    CloseHandle(blocked);
  }
#endif
  {
    std::ofstream output(state, std::ios::binary | std::ios::trunc);
    output << R"({"version":999})";
  }
  const auto unknown_state = Read(state);
  Check(!library::InitializeState(root, &error) && library::HiddenCount() == 2,
        "unsupported versions leave the last valid in-memory state available");
  Check(!library::UnhideAll(&error) && library::HiddenCount() == 2 && Read(state) == unknown_state,
        "a failed mutation cannot overwrite unsupported data or clear the published hides");
  {
    std::ofstream output(state, std::ios::binary | std::ios::trunc);
    output << valid_state;
  }
  Check(!library::Hide("song key", library::HideReason::kManual, &error), "raw song keys are not persistent identities");
  Check(!library::Unhide("song key", &error), "unhide requires a persistent identity");
  Check(library::Hide(second.identity, library::HideReason::kManual, &error), "hide another package member");
  const auto before_unhide = library::VisibilityGeneration();
  Check(library::Unhide(first.identity, &error) && !library::IsHidden(first.identity) &&
        library::IsHidden(second.identity) && library::IsHidden(built_in) &&
        library::VisibilityGeneration() > before_unhide,
        "unhide restores only the selected song and changes the visibility generation");
  const auto after_unhide = library::VisibilityGeneration();
  const auto unhidden_state = Read(state);
  Check(library::Unhide(first.identity, &error) && Read(state) == unhidden_state &&
        library::VisibilityGeneration() == after_unhide,
        "repeating an unhide leaves the file and visibility generation unchanged");
  Check(library::Unhide(built_in, &error) && library::InitializeState(root, &error) &&
        !library::IsHidden(first.identity) && !library::IsHidden(built_in) &&
        library::HiddenCount() == 1 && library::IsHidden(second.identity),
        "single-song unhide also clears a recovery hide and both removals survive reload");
  Check(library::UnhideAll(&error) && library::HiddenCount() == 0 && library::Dates(digest).has_value(),
        "unhide all clears remaining records while retaining dates");

  std::error_code ec;
  fs::remove_all(root, ec);
  return failures != 0;
}
