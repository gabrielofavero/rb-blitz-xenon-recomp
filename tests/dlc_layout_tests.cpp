// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Unit tests for the DLC directory layout in src/fs/dlc_layout.h, which
// src/hooks/dlc.cpp registers with the SDK as an extra read-only content root. No
// SDK, no game image, no boot: the questions are which directory names the SDK will
// look up, which entries are packages, what a misplaced file reports, and which of
// those answers leaves the hook with nothing to register.
//
// What is pinned here is the layout the guest's own enumeration depends on: the SDK
// formats the search path with fmt("{:08X}") and looks up the *exact* directory name,
// so a lower-case or wider-level spelling enumerates nothing, and a package is either
// a directory or an STFS container - not a stray file with a promising name.

#include "check.h"

#include "fs/dlc_layout.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace rb_blitz::fs;
using namespace rb_blitz::test;

namespace fs = std::filesystem;

// A file with whatever content the case needs, so the STFS magic check is exercised
// on real bytes rather than on names.
void WriteFile(const fs::path& path, const std::string& contents) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream file(path, std::ios::binary);
  file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

// A scratch tree shaped like the shipped one:
//
//   <temp>/rb_blitz-dlc-layout/game/dlc/...
//
// `game` stands in for game_data_root, so ResolveDlcRoot's default is checked against
// a directory that exists.
struct Scratch {
  fs::path base;
  fs::path game;
  fs::path root;

  Scratch() {
    std::error_code ec;
    base = fs::temp_directory_path(ec) / "rb_blitz-dlc-layout";
    fs::remove_all(base, ec);
    game = base / "game";
    root = game / "dlc";
    fs::create_directories(root, ec);
  }

  ~Scratch() {
    std::error_code ec;
    fs::remove_all(base, ec);
  }
};

const DlcPackage* FindPackage(const DlcScanResult& scan, const std::string& file_name) {
  for (const auto& package : scan.packages) {
    if (package.file_name == file_name) {
      return &package;
    }
  }
  return nullptr;
}

const DlcScanResult::Rejected* FindRejected(const DlcScanResult& scan,
                                            const std::string& entry) {
  for (const auto& rejected : scan.rejected) {
    if (rejected.entry == entry) {
      return &rejected;
    }
  }
  return nullptr;
}

bool Mentions(const DlcScanResult::Rejected* rejected, const std::string& text) {
  return rejected != nullptr && rejected->reason.find(text) != std::string::npos;
}

// A fraction of the real world: RB3's DLC packages are LIVE containers named with a
// 40-digit content id, Blitz's own are 32-digit, and both are files.
const char* kRb3Package = "65CC8CBB5AE04F1917CF420B5F6346F93109177445";
const char* kBlitzPackage = "0000000818E2A242C8CFE9375841122D";

}  // namespace

int main() {
  BeginCase("the configured root resolves against the game data root");
  {
    Scratch s;
    CHECK_TRUE(ResolveDlcRoot("", s.game) == s.game / "dlc");
    CHECK_TRUE(ResolveDlcRoot("dlc", s.game) == s.game / "dlc");
    CHECK_TRUE(ResolveDlcRoot("./dlc", s.game) == s.game / "dlc");
    CHECK_TRUE(ResolveDlcRoot("extra/dlc", s.game) == s.game / "extra" / "dlc");
    CHECK_TRUE(ResolveDlcRoot("../other", s.game) == s.game.parent_path() / "other");
    // An absolute value is honoured as given, the way --game_data_root is.
    const fs::path elsewhere = s.base / "elsewhere";
    CHECK_TRUE(ResolveDlcRoot(elsewhere.string(), s.game) == elsewhere);
  }

  BeginCase("missing DLC folders use the write access of their nearest existing directory");
  {
    Scratch s;
    const auto writable = [](const fs::path& directory) { return directory.filename() == "dlc"; };
    CHECK_TRUE(CanWriteDlcRoot(s.root, writable));
    CHECK_TRUE(CanWriteDlcRoot(s.root / "missing" / "child", writable));
    CHECK_FALSE(fs::exists(s.root / "missing"));
    CHECK_FALSE(CanWriteDlcRoot(s.game / "other" / "dlc", writable));
    WriteFile(s.root / "file", "not a directory");
    CHECK_FALSE(CanWriteDlcRoot(s.root / "file", writable));
    CHECK_FALSE(CanWriteDlcRoot(s.root / "file" / "child", writable));
  }

  BeginCase("content root names are 8 upper-case hex digits");
  {
    CHECK_TRUE(IsContentRootName("5841122D"));
    CHECK_TRUE(IsContentRootName("45410914"));
    CHECK_TRUE(IsContentRootName("00000002"));
    CHECK_TRUE(IsContentRootName("00009000"));
    // The content root's own xuid level: a whole content-root subtree copied in here
    // must be reported, not enumerate nothing.
    CHECK_FALSE(IsContentRootName("0000000000000000"));
    CHECK_FALSE(IsContentRootName("B13EBABEBABEBABE"));
    // Lower case: the SDK looks the name up with fmt("{:08X}").
    CHECK_FALSE(IsContentRootName("5841122d"));
    CHECK_FALSE(IsContentRootName("00000002 "));
    CHECK_FALSE(IsContentRootName("Headers"));
    CHECK_FALSE(IsContentRootName("0000000G"));
    CHECK_FALSE(IsContentRootName("5841122"));
    CHECK_FALSE(IsContentRootName(""));
  }

  BeginCase("a package is an STFS container, not just any file");
  {
    Scratch s;
    const fs::path type_root = s.root / "5841122D" / "00009000";
    WriteFile(type_root / "live-container", "LIVE\x00\x01\x02\x03");
    WriteFile(type_root / "con-container", "CON more-header");
    WriteFile(type_root / "pirs-container", "PIRS more-header");
    WriteFile(type_root / "notes.txt", "where do the songs go?");

    CHECK_TRUE(LooksLikeContentPackage(type_root / "live-container"));
    CHECK_TRUE(LooksLikeContentPackage(type_root / "con-container"));
    CHECK_TRUE(LooksLikeContentPackage(type_root / "pirs-container"));
    CHECK_FALSE(LooksLikeContentPackage(type_root / "notes.txt"));
    CHECK_FALSE(LooksLikeContentPackage(type_root / "does-not-exist"));

    const DlcScanResult scan = ScanDlcRoot(s.root);
    CHECK_EQ(scan.packages.size(), 3);
    CHECK_EQ(scan.rejected.size(), 1);
    CHECK_TRUE(Mentions(FindRejected(scan, "5841122D/00009000/notes.txt"), "content package"));
  }

  BeginCase("the shipped layout enumerates both titles");
  {
    Scratch s;
    const fs::path rb3 = s.root / "45410914" / "00000002";
    const fs::path blitz = s.root / "5841122D" / "00009000";

    // RB3 DLC: one 803 MB LIVE container.
    WriteFile(rb3 / kRb3Package, "LIVE\x00\x00\x00\x00");
    // Blitz's own DLC: the packages live in the common xuid directory in the content
    // root, and here they are what they are on disk.
    WriteFile(blitz / kBlitzPackage, "LIVE\x00\x00\x00\x00");
    // The extracted form has to keep working: one directory per installed item.
    std::error_code ec;
    fs::create_directories(blitz / "00000100D0CD8243CA4C115D5841122D", ec);

    const DlcScanResult scan = ScanDlcRoot(s.root);
    CHECK_EQ(scan.packages.size(), 3);
    CHECK_EQ(scan.rejected.size(), 0);

    const DlcPackage* rb3_package = FindPackage(scan, kRb3Package);
    CHECK_TRUE(rb3_package != nullptr);
    if (rb3_package != nullptr) {
      CHECK_TRUE(rb3_package->title_id == "45410914");
      CHECK_TRUE(rb3_package->content_type == "00000002");
      CHECK_TRUE(fs::is_regular_file(rb3_package->host_path));
    }

    const DlcPackage* blitz_package = FindPackage(scan, kBlitzPackage);
    CHECK_TRUE(blitz_package != nullptr);
    if (blitz_package != nullptr) {
      CHECK_TRUE(blitz_package->title_id == "5841122D");
      CHECK_TRUE(blitz_package->content_type == "00009000");
    }

    const DlcPackage* extracted = FindPackage(scan, "00000100D0CD8243CA4C115D5841122D");
    CHECK_TRUE(extracted != nullptr);
    if (extracted != nullptr) {
      CHECK_TRUE(fs::is_directory(extracted->host_path));
    }
  }

  BeginCase("what cannot be content is reported, not ignored");
  {
    Scratch s;
    // A file where a title directory belongs.
    WriteFile(s.root / "README.txt", "drop the packages in <title id>/<type>/");
    // A directory whose name is not a title id at all.
    std::error_code ec;
    fs::create_directories(s.root / "rhythm" / "00000002", ec);
    // The .header level of the content root, which is not content.
    fs::create_directories(s.root / "45410914" / "Headers" / "00000002", ec);
    // Content that is not a package: what a MOGG or an ark looks like.
    WriteFile(s.root / "45410914" / "00000002" / "song.dat", "MOGG not a container");

    const DlcScanResult scan = ScanDlcRoot(s.root);
    CHECK_EQ(scan.packages.size(), 0);
    CHECK_EQ(scan.rejected.size(), 4);
    CHECK_TRUE(Mentions(FindRejected(scan, "README.txt"), "not a directory"));
    CHECK_TRUE(Mentions(FindRejected(scan, "rhythm"), "not a title_id"));
    CHECK_TRUE(Mentions(FindRejected(scan, "45410914/Headers"), "not a content_type"));
    CHECK_TRUE(Mentions(FindRejected(scan, "45410914/00000002/song.dat"), "content package"));
  }

  BeginCase("an absent DLC directory is the normal case");
  {
    Scratch s;
    const DlcScanResult missing = ScanDlcRoot(s.base / "nothing-here");
    CHECK_EQ(missing.packages.size(), 0);
    // No noise either: the folder being absent is not a user mistake.
    CHECK_EQ(missing.rejected.size(), 0);

    const DlcScanResult empty = ScanDlcRoot(s.root);
    CHECK_EQ(empty.packages.size(), 0);
    CHECK_EQ(empty.rejected.size(), 0);
  }

  BeginCase("the registration decision is a precondition chain, in the hook's order");
  {
    // src/hooks/dlc.cpp asks this and does nothing else with the answer, so the
    // outcomes and their order are the whole of what it decides. Each step is a
    // precondition of the next: nothing configured at all reads differently from
    // something configured that holds nothing, a source that holds nothing is not
    // reported as unregisterable, and a count from the other source is deliberately
    // passed where the hook cannot produce it (structured packages with no configured
    // source) to pin that the counts, not the inputs, are what a registration is made
    // of.
    CHECK_TRUE(DecideDlcRegistration(false, 0, 0, false) == DlcRegistration::kNoDirectory);
    CHECK_TRUE(DecideDlcRegistration(false, 0, 0, true) == DlcRegistration::kNoDirectory);
    CHECK_TRUE(DecideDlcRegistration(false, 3, 2, true) == DlcRegistration::kNoDirectory);

    CHECK_TRUE(DecideDlcRegistration(true, 0, 0, false) == DlcRegistration::kNoSource);
    CHECK_TRUE(DecideDlcRegistration(true, 0, 0, true) == DlcRegistration::kNoSource);

    CHECK_TRUE(DecideDlcRegistration(true, 1, 0, false) == DlcRegistration::kNoContentManager);
    CHECK_TRUE(DecideDlcRegistration(true, 0, 7, false) == DlcRegistration::kNoContentManager);
    CHECK_TRUE(DecideDlcRegistration(true, 1, 7, false) == DlcRegistration::kNoContentManager);

    CHECK_TRUE(DecideDlcRegistration(true, 1, 0, true) == DlcRegistration::kRegisterStructured);
    CHECK_TRUE(DecideDlcRegistration(true, 7, 0, true) == DlcRegistration::kRegisterStructured);
    CHECK_TRUE(DecideDlcRegistration(true, 0, 3, true) == DlcRegistration::kRegisterLibrary);
    CHECK_TRUE(DecideDlcRegistration(true, 0, 1, true) == DlcRegistration::kRegisterLibrary);

    // Both sources at once: the structured root and a library each keep their own
    // items, so the two are registered together rather than one replacing the other.
    CHECK_TRUE(DecideDlcRegistration(true, 1, 1, true) == DlcRegistration::kRegisterBoth);
    CHECK_TRUE(DecideDlcRegistration(true, 7, 9, true) == DlcRegistration::kRegisterBoth);
  }

  BeginCase("a root is the structured layout only when it has a title level");
  {
    Scratch s;
    // The shipped layout, and the one that is a file rather than a package.
    WriteFile(s.root / "45410914" / "00000002" / kRb3Package, "LIVE a container");
    CHECK_TRUE(HasStructuredLayout(s.root));

    // A flat library: containers at the top, nothing that looks like a title level.
    Scratch flat;
    WriteFile(flat.root / "Adele - Skyfall", "CON a container");
    WriteFile(flat.root / "ACDC - Back in Black", "CON a container");
    // A hexadecimal filename alone is not a structured title directory.
    WriteFile(flat.root / "45410914", "CON a container");
    CHECK_FALSE(HasStructuredLayout(flat.root));

    // Nested is still a library: the title level is read at the root alone.
    Scratch nested;
    WriteFile(nested.root / "packs" / "45410914" / "00000002" / kRb3Package, "CON a container");
    CHECK_FALSE(HasStructuredLayout(nested.root));

    // Lower case is not a title level, the same way ScanDlcRoot refuses it: the SDK
    // looks the directory up with fmt("{:08X}"), so a folder of loose containers named
    // like that is read as a library instead.
    Scratch lower;
    WriteFile(lower.root / "4541091a" / "00000002" / kRb3Package, "LIVE x");
    CHECK_FALSE(HasStructuredLayout(lower.root));

    Scratch missing;
    CHECK_FALSE(HasStructuredLayout(missing.base / "nothing-here"));
  }

  BeginCase("what was scanned is what the decision is made from");
  {
    Scratch s;
    // A real tree: the directory exists, no package is in it yet, and the SDK can
    // take a root - so the only thing standing between the hook and registering is
    // the scan. This is the case that used to be "nothing to mount".
    const DlcScanResult empty = ScanDlcRoot(s.root);
    CHECK_TRUE(DecideDlcRegistration(true, empty.packages.size(), 0, true) ==
               DlcRegistration::kNoSource);

    WriteFile(s.root / "45410914" / "00000002" / kRb3Package, "LIVE a container");
    const DlcScanResult one = ScanDlcRoot(s.root);
    CHECK_EQ(one.packages.size(), 1);
    CHECK_TRUE(DecideDlcRegistration(true, one.packages.size(), 0, true) ==
               DlcRegistration::kRegisterStructured);
    // A scan that found a package but no manager still refuses, and the package is
    // not lost - the caller has it, it just has nowhere to hand it.
    CHECK_TRUE(DecideDlcRegistration(true, one.packages.size(), 0, false) ==
               DlcRegistration::kNoContentManager);
  }

  // The list the scan is handed, not the registration decision: a folder named twice is one
  // root because the scan files a repeated package under a second name rather than skipping it
  // (measured 600 items for a 300-package folder, out/_swap/menu-run/refresh12, 2026-10-15).
  BeginCase("a folder named twice is one library root");
  {
    const fs::path one = "Songs";
    const fs::path other = "Other";

    std::vector<fs::path> same{one, other, one};
    const std::vector<fs::path> deduped = UniqueLibraryRoots(same);
    CHECK_EQ(deduped.size(), 2);
    CHECK_TRUE(deduped[0] == one);
    CHECK_TRUE(deduped[1] == other);

    // The spelling decides after normalisation, not the string: a trailing separator or a
    // `..` step names the same folder, so it is dropped like an exact repeat.
    std::vector<fs::path> spelled{fs::path("Songs") / "", one / ".." / "Songs", one};
    CHECK_EQ(UniqueLibraryRoots(spelled).size(), 1);

    // Two genuinely different trees stay two, and only the FIRST spelling of a repeat is
    // kept - the roots are part of the cache's fingerprint.
    std::vector<fs::path> distinct{one, other};
    CHECK_EQ(UniqueLibraryRoots(distinct).size(), 2);
    std::vector<fs::path> empty;
    CHECK_EQ(UniqueLibraryRoots(empty).size(), 0);
    std::vector<fs::path> repeated{one, one};
    const std::vector<fs::path> kept = UniqueLibraryRoots(repeated);
    CHECK_EQ(kept.size(), 1);
    CHECK_TRUE(kept[0] == one);
  }

  return Finish();
}
