// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/dlc_song_metadata.h"
#include "fs/dlc_library.h"
#include "hooks/menu_music_package.h"
#include "library/song_management_runtime.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <string_view>
#include "sdk_file_test_app.h"
#include <rex/filesystem/file.h>
#include <rex/filesystem/file_system_factory.h>

int main(int argc, char** argv) {
  FileServiceApp app;
  CHECK_TRUE(app.Init(rex::CLIArgList::Parse(std::span<const std::string>{})).has_value());
  auto* factory=REX_INTERFACE(rex::filesystem::IFileSystemFactory);
  CHECK_TRUE(factory); if(!factory)return rb_blitz::test::Finish();
  // Opt-in, read-only audit of actual package mounts and metadata reads.
  if (argc == 4 && std::string_view(argv[1]) == "--audit") {
    const auto scan = rb_blitz::fs::ScanDlcLibraries({std::filesystem::path(argv[2])});
    size_t songs = 0, failed = scan.rejected.size();
    for (const auto& issue : scan.rejected) {
      std::fprintf(stderr, "%s: %s\n", issue.entry.c_str(), issue.reason.c_str());
    }
    for (const auto& item : scan.items) {
      std::error_code ec;
      auto package = rb_blitz::fs::MountPackage("\\Device\\SongSafetyProbe", item.host_path, ec);
      const auto count = package ? rb_blitz::fs::ReadDeviceSongMetadata(*package).size() : 0;
      if (!count) {
        ++failed;
        std::fprintf(stderr, "%s: %s\n", rb_blitz::fs::LibraryRootKey(item.host_path).c_str(),
                     package ? "no readable song metadata" : "mount failed");
      }
      songs += count;
    }
    std::fprintf(stderr, "%zu containers, %zu songs, %zu failures\n", scan.items.size(), songs, failed);
    return failed || scan.items.size() != std::stoul(argv[3]) ? 1 : 0;
  }
  if (argc == 2) {
    std::error_code ec;
    const auto package=rb_blitz::fs::MountPackage("\\Device\\SongSafetyProbe",argv[1],ec);
    std::printf("song content: %s\n",package ? "static" : "refused or unreadable");
    return package ? 0 : 1;
  }
  using namespace rb_blitz::test;
  const auto root = std::filesystem::temp_directory_path() /
      ("rbbz-song-safety-" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(root);
  const auto inspect = [&] {
    auto files=factory->Create();
    rex::filesystem::MountEntry entry{"\\Device\\SongSafetyTest",rex::filesystem::ProviderType::kHostDirectory,root};
    std::string reason;
    entry.validator=std::make_shared<const rex::filesystem::MountValidator>(
        [&](const rex::filesystem::IMountValidationView& view)->rex::Result<void>{
          return rb_blitz::fs::IsSafeSongContent(view,&reason) ? rex::Ok()
              : rex::Err(rex::ErrorCategory::kValidation,reason);
        });
    auto mounted=files->Mount(entry);
    if(!mounted) CHECK_TRUE(files->GetMounts().empty());
    return mounted.has_value();
  };

  BeginCase("a content package without song metadata remains mountable");
  CHECK_TRUE(inspect());

  BeginCase("a static songs.dta remains mountable");
  std::filesystem::create_directories(root / "songs");
  {
    std::ofstream file(root / "songs" / "songs.dta", std::ios::binary);
    file << "(demo (name \"Stage {dive} #1\") (artist 'Blitz'))";
  }
  CHECK_TRUE(inspect());

  BeginCase("external folder bytes stay read-only through the package file interface");
  {
    namespace fs = rex::filesystem;
    std::error_code ec;
    auto package = rb_blitz::fs::MountPackage("\\Device\\SongDirectory", root, ec);
    CHECK_TRUE(package);
    if (package) {
      auto& files = package->Files();
      const auto existing = package->Path("songs\\songs.dta");
      const auto missing = package->Path("songs\\new.dta");
      fs::OpenOptions options;
      options.access = fs::Access::kReadAccess | fs::Access::kWriteAccess;
      auto opened = files.Open(existing, options);
      CHECK_TRUE(opened);
      std::array<uint8_t, 1> byte{};
      if (opened) {
        CHECK_TRUE(opened->file->Read(byte, 0));
        CHECK_EQ(byte[0], static_cast<uint8_t>('('));
        CHECK_FALSE(opened->file->Write(byte, 0));
        CHECK_FALSE(opened->file->SetLength(0));
        opened->file.reset();
      }
      options.disposition = fs::Disposition::kCreate;
      CHECK_FALSE(files.Open(missing, options));
      options.disposition = fs::Disposition::kOverwrite;
      CHECK_FALSE(files.Open(existing, options));
      CHECK_FALSE(files.Rename(existing, missing, false));
      CHECK_FALSE(files.Remove(existing));
      auto reopened = files.Open(existing, {});
      CHECK_TRUE(reopened);
      if (reopened) {
        CHECK_TRUE(reopened->file->Read(byte, 0));
        CHECK_EQ(byte[0], static_cast<uint8_t>('('));
      }
    }
  }

  BeginCase("read-only song streams support random access across the map and source boundary");
  {
    namespace disk = std::filesystem;
    const auto base = disk::canonical(root);
    const auto folder = base / "fixture" / "generation";
    const auto source = base / "original.bin";
    disk::create_directories(folder / "songs/fixture");
    std::ofstream(folder / "songs/fixture/fixture.mogg", std::ios::binary) << "map";
    std::ofstream(source, std::ios::binary) << std::string(28, 'x') << "payload";
    CHECK_TRUE(rb_blitz::fs::BindStreamedAudio(folder, source, 28));
    std::error_code ec;
    auto package = rb_blitz::fs::MountPackage("\\Device\\StreamTest", folder, ec);
    CHECK_TRUE(package);
    if (package) {
      auto& files = package->Files();
      const auto name = package->Path("songs\\fixture\\fixture.mogg");
      const auto stat = files.Stat(name);
      CHECK_TRUE(stat && stat->size == 10);
      auto opened = files.Open(name, {});
      CHECK_TRUE(opened);
      if (opened) {
        std::array<uint8_t, 5> bytes{};
        CHECK_TRUE(opened->file->Read(bytes, 1).value_or(0) == 5);
        CHECK_TRUE(std::string_view(reinterpret_cast<char*>(bytes.data()), 5) == "appay");
        CHECK_TRUE(opened->file->Read(bytes, 8).value_or(0) == 2);
        CHECK_TRUE(bytes[0] == 'a' && bytes[1] == 'd');
        CHECK_FALSE(opened->file->Read(bytes, 10));
        CHECK_FALSE(opened->file->Write(bytes, 3));
        const auto view = opened->file->View();
        CHECK_TRUE(view && std::string_view(reinterpret_cast<const char*>(view->data()),
                                            view->size()) == "mappayload");
        opened->file.reset();
      }
      std::ofstream(source, std::ios::binary | std::ios::app) << "changed";
      CHECK_FALSE(files.Open(name, {}));
    }
  }

  BeginCase("an autorun DTA in any package directory is refused");
  std::filesystem::create_directories(root / "unexpected");
  {
    std::ofstream file(root / "unexpected" / "songs.dta", std::ios::binary);
    file << "#ifdef INIT_SYNC #autorun {do {sprint \"hello\"}} #endif";
  }
  CHECK_FALSE(inspect());

  BeginCase("a script-bearing metadata file is refused even beside a safe one");
  std::filesystem::remove(root / "unexpected" / "songs.dta");
  std::filesystem::create_directories(root / "songs" / "gen");
  {
    std::ofstream file(root / "songs" / "gen" / "songs.dta", std::ios::binary);
    file << "(song (name {run exploit}))";
  }
  CHECK_FALSE(inspect());

  BeginCase("lookup reuses validated candidate bytes and rereads ambiguous names");
  const auto candidates = root / "Metadata Candidates";
  std::filesystem::create_directories(candidates / "songs");
  const auto candidate_path = candidates / "songs" / "songs.dta";
  {
    namespace fs = rex::filesystem;
    constexpr std::string_view checked = R"((alpha (name "Song") (artist "Demo") (song (name "songs/a/a"))))";
    constexpr std::string_view current = R"((bravo (name "Song") (artist "Demo") (song (name "songs/a/a"))))";
    static_assert(checked.size() == current.size());
    std::ofstream(candidate_path, std::ios::binary) << checked;

    auto metadata = std::make_shared<rb_blitz::fs::ValidatedSongMetadata>();
    auto files = factory->Create();
    fs::MountEntry entry{"\\Device\\CandidateTest", fs::ProviderType::kHostDirectory, candidates};
    entry.validator = std::make_shared<const fs::MountValidator>(
        [metadata](const fs::IMountValidationView& view) -> rex::Result<void> {
          std::string reason;
          return rb_blitz::fs::IsSafeSongContent(view, &reason, metadata.get()) ? rex::Ok()
              : rex::Err(rex::ErrorCategory::kValidation, std::move(reason));
        });
    const auto mounted = files->Mount(entry);
    CHECK_TRUE(mounted);
    if (mounted) {
      auto nodes = std::make_shared<std::vector<fs::MountValidationNode>>();
      rb_blitz::fs::PackageView package(std::move(files), std::move(entry), std::move(nodes), metadata);
      std::ofstream(candidate_path, std::ios::binary | std::ios::trunc) << current;

      CHECK_TRUE(metadata->Find("songs\\SONGS.DTA", checked.size()).empty());
      CHECK_TRUE(metadata->Find("songs\\songs.dta", checked.size() + 1).empty());
      std::vector<uint8_t> raw;
      const auto cached = rb_blitz::fs::ReadDeviceSongMetadata(package, &raw);
      CHECK_TRUE(cached.size() == 1 && cached.front().key == "alpha");
      CHECK_TRUE(std::ranges::equal(raw, checked));

      // Inject a second validated spelling to model two exact container nodes.
      metadata->Remember("songs\\SONGS.DTA", {checked.begin(), checked.end()});
      const auto reread = rb_blitz::fs::ReadDeviceSongMetadata(package, &raw);
      CHECK_TRUE(reread.size() == 1 && reread.front().key == "bravo");
      CHECK_TRUE(std::ranges::equal(raw, current));
    }
  }

  BeginCase("every open serves the validated song copy without changing its source");
  {
    const std::string source = "(demo ('song_id' demo#) (song (name songs/demo/demo)) "
        "(context {do {$world iterate PostProc $p {$p set saturation 40}}}))";
    std::ofstream(candidate_path, std::ios::binary | std::ios::trunc) << source;
    std::error_code ec;
    auto package = rb_blitz::fs::MountPackage("\\Device\\StaticCopy", candidates, ec);
    CHECK_TRUE(package);
    if (package) {
      std::vector<uint8_t> normalized;
      CHECK_EQ(rb_blitz::fs::ReadDeviceSongMetadata(*package, &normalized).size(), 1u);
      const std::string text(normalized.begin(), normalized.end());
      CHECK_TRUE(text.size() == source.size() && text.find("context") == std::string::npos);
      CHECK_TRUE(text.find("'demo#'") != std::string::npos);
      auto opened = package->Files().Open(package->Path("songs\\songs.dta"), {});
      CHECK_TRUE(opened);
      if (opened) {
        std::vector<uint8_t> actual(source.size());
        CHECK_TRUE(opened->file->Read(std::span(actual).subspan(7), 7));
        CHECK_TRUE(opened->file->Read(std::span(actual).first(7), 0));
        CHECK_TRUE(actual == normalized);
        CHECK_FALSE(opened->file->Write(actual, 0));
      }
    }
    std::ifstream file(candidate_path, std::ios::binary);
    std::string disk;
    std::getline(file, disk);
    CHECK_TRUE(disk == source);
  }

  BeginCase("a mounted package snapshot covers every declared song and survives a rename");
  const auto pack = root / "Management Pack";
  const auto renamed = root / "Moved Pack";
  std::filesystem::create_directories(pack / "songs" / "a");
  std::filesystem::create_directories(pack / "songs" / "b");
  const auto chart = std::filesystem::path("songs") / "a" / "a.mid";
  {
    std::ofstream metadata(pack / "songs" / "songs.dta", std::ios::binary);
    metadata << R"((a (name "First") (artist "Demo") (song_id 1234) (song (name "songs/a/a")))
                     (b (name "Second") (artist "Demo") (song_id 1235) (song (name "songs/b/b"))))";
    std::ofstream(pack / chart, std::ios::binary) << "chart 1";
    std::ofstream(pack / "songs" / "b" / "b.mid", std::ios::binary) << "chart 2";
  }
  using rb_blitz::library::ReadPackage;
  const auto original = ReadPackage(pack);
  CHECK_TRUE(original);
  if (original) {
    CHECK_TRUE(original->name == "Management Pack");
    CHECK_EQ(original->songs.size(), 2u);
    const auto has_song = [&](std::string_view key, int32_t id) {
      return std::ranges::any_of(original->songs, [&](const auto& song) {
        return song.key == key && song.guest_id == id && !song.identity.empty();
      });
    };
    CHECK_TRUE(has_song("a", 1234));
    CHECK_TRUE(has_song("b", 1235));
  }
  std::filesystem::rename(pack, renamed);
  const auto moved = ReadPackage(renamed);
  CHECK_TRUE(moved && original && moved->identity == original->identity);
  CHECK_TRUE(moved && moved->path == renamed);

  BeginCase("an equal-length chart replacement changes the validated package identity");
  std::ofstream(renamed / chart, std::ios::binary | std::ios::trunc) << "chart 3";
  const auto changed = ReadPackage(renamed);
  CHECK_TRUE(changed && moved && changed->identity != moved->identity);

  BeginCase("a cold menu request can take validated stream facts without a chart result");
  namespace music = rb_blitz::shell_music;
  const auto known = root / "known.con";
  const auto missing = root / "missing.con";
  const std::array paths{known, missing};
  music::ColdMusicHandoff handoff;
  handoff.Start(paths);
  const auto generation = handoff.Wanted(known);
  CHECK_TRUE(generation);
  CHECK_FALSE(handoff.Take(missing));
  CHECK_FALSE(handoff.Wanted(missing));
  if (generation) {
    const rb_blitz::fs::TreeFingerprint stamp{11, 1, 42};
    const music::PackageMusicFacts facts{{{"songs/demo/demo"}, {}}, {}};
    handoff.Offer(known, {*generation, stamp, facts});
    const auto supplied = handoff.Take(known);
    CHECK_TRUE(supplied && supplied->stamp == stamp && supplied->facts.metadata.empty());
    CHECK_TRUE(supplied && supplied->facts.files.streams == facts.files.streams);
    CHECK_TRUE(handoff.ApplyIfCurrent(*generation, [] {}));
    CHECK_FALSE(handoff.Take(known));

    handoff.Stop();
    handoff.Start(paths);
    handoff.Offer(known, {*generation, stamp, facts});
    CHECK_FALSE(handoff.ApplyIfCurrent(*generation, [] {}));
    CHECK_FALSE(handoff.Take(known));
  }

  std::error_code ec;
  std::filesystem::remove(candidate_path, ec);
  std::filesystem::remove(candidates / "songs", ec);
  std::filesystem::remove(candidates, ec);
  std::filesystem::remove_all(renamed, ec);
  std::filesystem::remove(root / "songs" / "gen" / "songs.dta", ec);
  std::filesystem::remove(root / "songs" / "songs.dta", ec);
  std::filesystem::remove(root / "songs" / "gen", ec);
  std::filesystem::remove(root / "songs", ec);
  std::filesystem::remove(root / "unexpected", ec);
  std::filesystem::remove(root, ec);
  return Finish();
}
