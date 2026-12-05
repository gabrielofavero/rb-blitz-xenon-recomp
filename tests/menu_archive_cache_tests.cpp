// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/menu_archive_cache.h"

#include <chrono>
#include <fstream>

#include "fs/atomic_file.h"

namespace disk = std::filesystem;
using rb_blitz::fs::MenuArchiveCache;
using namespace rb_blitz::test;

void WriteFixture(const disk::path& path) {
  disk::create_directories(path.parent_path());
  std::ofstream file(path);
  file << "fixture";
  CHECK_TRUE(file.good());
}

int main() {
#ifdef _WIN32
  const uint32_t pid = GetCurrentProcessId();
#else
  const uint32_t pid = getpid();
#endif
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto cache = disk::temp_directory_path() /
      ("rbbz-menu-archive-test-" + std::to_string(pid) + "-" + std::to_string(stamp));
  const auto root = cache / "settings-menu";
  constexpr auto header = "gen/patch_xbox.hdr";
  constexpr auto patch = "gen/patch_xbox_0.ark";
  constexpr auto retail = "gen/settings_xbox_0.ark";
  std::string error;

  BeginCase("prune legacy archive copies and preserve unrelated paths");
  const auto stale = root / "2147483647";
  const auto live_legacy = root / std::to_string(pid);
  WriteFixture(stale / header);
  WriteFixture(stale / patch);
  WriteFixture(live_legacy / header);
  WriteFixture(root / "2147483647-backup" / header);
  WriteFixture(root / "2147483646" / patch);
  WriteFixture(root / "2147483646" / "gen/notes.txt");
  WriteFixture(cache / "shaders" / header);
#ifndef _WIN32
  WriteFixture(cache / "user-assets" / patch);
  disk::create_directories(root / "2147483645");
  disk::create_directory_symlink(cache / "user-assets" / "gen", root / "2147483645" / "gen");
#endif

  MenuArchiveCache current;
  CHECK_TRUE(current.Prepare(cache, pid, &error));
  if (current.directory().empty()) return Finish();
  CHECK_FALSE(disk::exists(stale));
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_XBOX_UWP)
  CHECK_FALSE(disk::exists(live_legacy));
#else
  CHECK_TRUE(disk::exists(live_legacy / header));
#endif
  CHECK_TRUE(disk::exists(root / "2147483647-backup" / header));
  CHECK_FALSE(disk::exists(root / "2147483646" / patch));
  CHECK_TRUE(disk::exists(root / "2147483646" / "gen/notes.txt"));
  CHECK_TRUE(disk::exists(cache / "shaders" / header));
#ifndef _WIN32
  CHECK_TRUE(disk::is_symlink(root / "2147483645" / "gen"));
  CHECK_TRUE(disk::exists(cache / "user-assets" / patch));
#endif

  BeginCase("reap an interrupted launch while retaining a mounted archive");
  const auto mounted = current.directory();
  WriteFixture(mounted / header);
  WriteFixture(mounted / retail);
  CHECK_TRUE(current.Prepare(cache, pid, &error));
  CHECK_TRUE(current.directory() == mounted);
  disk::path interrupted;
  {
    MenuArchiveCache failed_launch;
    CHECK_TRUE(failed_launch.Prepare(cache, pid, &error));
    interrupted = failed_launch.directory();
    if (interrupted.empty()) return Finish();
    CHECK_TRUE(interrupted != mounted);
    WriteFixture(interrupted / patch);
  }
  CHECK_TRUE(disk::exists(interrupted / patch));

  MenuArchiveCache replacement;
  CHECK_TRUE(replacement.Prepare(cache, pid, &error));
  CHECK_FALSE(disk::exists(interrupted));
  CHECK_TRUE(disk::exists(mounted / header));
  CHECK_TRUE(disk::exists(mounted / retail));

  BeginCase("remove the current session after title shutdown");
  const auto replacement_dir = replacement.directory();
  current.Close();
  CHECK_FALSE(disk::exists(mounted));
  CHECK_TRUE(disk::is_directory(replacement_dir));
  replacement.Close();
  CHECK_FALSE(disk::exists(replacement_dir));
  disk::remove_all(cache);
  return Finish();
}
