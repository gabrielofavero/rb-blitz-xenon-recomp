// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/dlc_song_metadata.h"
#include "library/song_management_runtime.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include "sdk_file_test_app.h"
#include <rex/filesystem/file.h>
#include <rex/filesystem/file_system_factory.h>

int main(int argc, char** argv) {
  FileServiceApp app;
  CHECK_TRUE(app.Init(rex::CLIArgList::Parse(std::span<const std::string>{})).has_value());
  auto* factory=REX_INTERFACE(rex::filesystem::IFileSystemFactory);
  CHECK_TRUE(factory); if(!factory)return rb_blitz::test::Finish();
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

  std::error_code ec;
  std::filesystem::remove_all(renamed, ec);
  std::filesystem::remove(root / "songs" / "gen" / "songs.dta", ec);
  std::filesystem::remove(root / "songs" / "songs.dta", ec);
  std::filesystem::remove(root / "songs" / "gen", ec);
  std::filesystem::remove(root / "songs", ec);
  std::filesystem::remove(root / "unexpected", ec);
  std::filesystem::remove(root, ec);
  return Finish();
}
