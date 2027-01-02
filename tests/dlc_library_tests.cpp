// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// Unit tests for the flat DLC library in src/fs/dlc_library.h, which
// src/hooks/dlc.cpp scans and hands to the SDK content manager
// (ContentManager::set_extra_content_library()). No SDK, no game image, no boot: the
// questions are what a package says it is, what a recursive walk finds, and what a
// name has to look like before the guest can hand it back.
//
// The fixtures are real files with a real STFS prefix, because the parser reads fixed
// offsets out of it - a name-only fixture would prove nothing about the offsets that
// docs/tech-guides/dlc.md and the SDK's StfsHeader fix.

#include "check.h"

#include "fs/dlc_library.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace rb_blitz::fs;
using namespace rb_blitz::test;

namespace fs = std::filesystem;

// The header is big-endian and the two fields the scanner reads are not adjacent, so a
// fixture is built by writing them at their documented offsets into a prefix, then
// padding the file out to the smallest container the SDK will mount.
void WritePackage(const fs::path& path, const char* magic, uint32_t title_id,
                  uint32_t content_type, char payload_revision = 0) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);

  std::vector<char> bytes(kStfsHeaderSize, '\0');
  std::memcpy(bytes.data(), magic, 4);
  const auto store_be = [&bytes](std::size_t offset, uint32_t value) {
    bytes[offset] = static_cast<char>(value >> 24);
    bytes[offset + 1] = static_cast<char>(value >> 16);
    bytes[offset + 2] = static_cast<char>(value >> 8);
    bytes[offset + 3] = static_cast<char>(value);
  };
  store_be(kStfsContentTypeOffset, content_type);
  store_be(kStfsTitleIdOffset, title_id);
  bytes[0x385] = payload_revision;  // inside the STFS top hash

  std::ofstream file(path, std::ios::binary);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

void WriteFile(const fs::path& path, const std::string& contents) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream file(path, std::ios::binary);
  file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

struct Scratch {
  fs::path base;

  Scratch() {
    std::error_code ec;
    base = fs::temp_directory_path(ec) / "rb_blitz-dlc-library";
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);
  }

  ~Scratch() {
    std::error_code ec;
    fs::remove_all(base, ec);
  }
};

const LibraryItem* FindItem(const LibraryScanResult& scan, const uint32_t title_id,
                            const uint32_t content_type, const std::string& file_name) {
  for (const auto& item : scan.items) {
    if (item.title_id == title_id && item.content_type == content_type &&
        item.file_name == file_name) {
      return &item;
    }
  }
  return nullptr;
}

const LibraryScanResult::Rejected* FindRejected(const LibraryScanResult& scan,
                                                const std::string& fragment) {
  for (const auto& rejected : scan.rejected) {
    if (rejected.entry.find(fragment) != std::string::npos) {
      return &rejected;
    }
  }
  return nullptr;
}

// What the dumped folder on this machine actually holds: RB3, RB2 and RB1 custom songs
// are CON containers of content type 1, and one RB1 marketplace package is LIVE.
constexpr uint32_t kRb3TitleId = 0x45410914;
constexpr uint32_t kRb2TitleId = 0x45410869;
constexpr uint32_t kRb1TitleId = 0x45410829;
constexpr uint32_t kBlitzTitleId = 0x5841122D;
constexpr uint32_t kSavedGame = 0x00000001;
constexpr uint32_t kMarketplace = 0x00000002;

}  // namespace

int main() {
  BeginCase("a package's identity is read from its own header, not its folder");
  {
    Scratch s;
    const fs::path package = s.base / "anything" / "nested" / "Adele - Skyfall";
    WritePackage(package, "CON ", kRb3TitleId, kSavedGame);

    PackageIdentity identity;
    std::string reason;
    CHECK_TRUE(ReadPackageIdentity(package, &identity, &reason) == PackageIdentityResult::kRead);
    CHECK_EQ(identity.title_id, kRb3TitleId);
    CHECK_EQ(identity.content_type, kSavedGame);

    // The two other magics are containers too.
    WritePackage(s.base / "pirs", "PIRS", kRb1TitleId, kMarketplace);
    WritePackage(s.base / "live", "LIVE", kRb2TitleId, kSavedGame);
    CHECK_TRUE(ReadPackageIdentity(s.base / "pirs", &identity, &reason) ==
               PackageIdentityResult::kRead);
    CHECK_EQ(identity.title_id, kRb1TitleId);
    CHECK_TRUE(ReadPackageIdentity(s.base / "live", &identity, &reason) ==
               PackageIdentityResult::kRead);
    CHECK_EQ(identity.title_id, kRb2TitleId);
  }

  BeginCase("what is not a container is silent, what cannot be mounted is reported");
  {
    Scratch s;
    // A library holds other files; they are not mistakes and only get counted.
    WriteFile(s.base / "song.dat", "MOGG not a container");
    WriteFile(s.base / "notes.txt", "where do the songs go?");

    PackageIdentity identity;
    std::string reason;
    CHECK_TRUE(ReadPackageIdentity(s.base / "song.dat", &identity, &reason) ==
               PackageIdentityResult::kNotPackage);
    CHECK_TRUE(ReadPackageIdentity(s.base / "notes.txt", &identity, &reason) ==
               PackageIdentityResult::kNotPackage);

    // The magic is there but the file cannot be an STFS container: that is reported,
    // because it is a package the user expected to work.
    WriteFile(s.base / "truncated", "CON \x00\x00\x00\x00");
    CHECK_TRUE(ReadPackageIdentity(s.base / "truncated", &identity, &reason) ==
               PackageIdentityResult::kUnreadable);
    CHECK_TRUE(reason.find("shorter") != std::string::npos);

    // A mountable container whose header names no title id has nowhere to be filed.
    WritePackage(s.base / "no-title", "LIVE", 0, kMarketplace);
    CHECK_TRUE(ReadPackageIdentity(s.base / "no-title", &identity, &reason) ==
               PackageIdentityResult::kUnreadable);
    CHECK_TRUE(reason.find("title id") != std::string::npos);
  }

  BeginCase("the scan report distinguishes roots and separates recoveries from failures");
  {
    LibraryScanResult scan;
    CHECK_TRUE(BadSongReport(scan).empty());
    scan.rejected = {{"D:/A/song.con", "bad header"}, {"E:/B/song.con", "missing\nMIDI"},
                     {"D:/A/song.con", "bad header"}};
    scan.recovered_tails = {"E:/B/song.songdta_ps4"};
    CHECK_TRUE(BadSongReport(scan) ==
               "D:/A/song.con: bad header\nE:/B/song.con: missing MIDI\n"
               "E:/B/song.songdta_ps4: [recovered] damaged final Ogg page omitted from cached audio\n");
  }

  BeginCase("a library is walked recursively");
  {
    Scratch s;
    // Flat, exactly like a dumped song folder ...
    WritePackage(s.base / "Adele - Skyfall", "CON ", kRb3TitleId, kSavedGame);
    WritePackage(s.base / "ACDC - Back in Black (Live)", "CON ", kRb3TitleId, kSavedGame);
    // ... and nested, because nothing says a library is one level deep.
    WritePackage(s.base / "Rock Band 2" / "pack" / "Blink-182 - Dammit", "CON ", kRb2TitleId,
                 kSavedGame);
    WritePackage(s.base / "Rock Band 1" / "deep" / "still" / "Deeper", "CON ", kRb1TitleId,
                 kSavedGame);
    // A folder that holds no package must not derail the walk.
    WriteFile(s.base / "badsongs" / "broken.dat", "not a package");

    const LibraryScanResult scan = ScanDlcLibraries({s.base});
    CHECK_EQ(scan.items.size(), 4);
    CHECK_EQ(scan.files_seen, 5);
    CHECK_EQ(scan.other_files, 1);
    CHECK_EQ(scan.rejected.size(), 0);
    // Presented as marketplace content, because a saved-game package is not a thing the
    // title lists (see the adaptation case below).
    CHECK_EQ(scan.adapted_saved_games, 4);
    CHECK_TRUE(FindItem(scan, kRb3TitleId, kMarketplace, "Adele - Skyfall") != nullptr);
    CHECK_TRUE(FindItem(scan, kRb2TitleId, kMarketplace, "Blink-182 - Dammit") != nullptr);
    CHECK_TRUE(FindItem(scan, kRb1TitleId, kMarketplace, "Deeper") != nullptr);
  }

  BeginCase("the depth cap includes level 32 and applies to each root");
  {
    Scratch s;
    const fs::path library = s.base / "library";
    const fs::path cache = s.base / "identities.cache";
    fs::path boundary = library;
    for (size_t depth = 0; depth < 32; ++depth) boundary /= "d";
    const fs::path nested_root = boundary / "a";
    WritePackage(library / "top", "LIVE", kRb3TitleId, kMarketplace);
    WritePackage(boundary / "last", "LIVE", kRb3TitleId, kMarketplace);
    WritePackage(nested_root / "nested", "LIVE", kRb3TitleId, kMarketplace);
    WritePackage(boundary / "b" / "too-deep", "LIVE", kRb3TitleId, kMarketplace);

    const std::set<std::string> limited{LibraryRootKey(library)};
    const auto scan = ScanDlcLibraries({library}, 0, 1);
    CHECK_EQ(scan.files_seen, 2);
    CHECK_EQ(scan.items.size(), 2);
    CHECK_TRUE(FindItem(scan, kRb3TitleId, kMarketplace, "last") != nullptr);
    CHECK_TRUE(scan.depth_limited_roots == limited);

    const auto cold = ScanDlcLibrariesCached({library, nested_root}, cache, 0, 1);
    CHECK_EQ(cold.items.size(), 3);
    CHECK_TRUE(FindItem(cold, kRb3TitleId, kMarketplace, "nested") != nullptr);
    CHECK_TRUE(cold.depth_limited_roots == limited);

    LibraryScanCacheStats stats;
    const auto warm = ScanDlcLibrariesCached({library, nested_root}, cache, 0, 1, &stats);
    CHECK_EQ(stats.reused, 3);
    CHECK_EQ(warm.items.size(), 3);
    CHECK_TRUE(warm.depth_limited_roots == limited);
  }

  BeginCase("indexed scan shares listings while probing only package candidates");
  {
    Scratch s;
    const auto root = fs::canonical(s.base);
    WritePackage(root / "extensionless", "CON ", kRb3TitleId, kSavedGame);
    WriteFile(root / "loose" / "song.mogg", "audio");
    DlcHeaderScanProgress scan;
    scan.inventory = std::make_unique<DlcInventory>();
    scan.inventory->native_asset = [](const fs::path& path) { return path.extension() == ".mogg"; };
    unsigned walks = 0;
    scan.walked = [&](const auto& jobs) {
      ++walks;
      CHECK_EQ(scan.checked.load(), 0u);
      CHECK_TRUE(jobs.size() == 1 && jobs.front().path == root / "extensionless");
    };
    const auto result = ScanDlcLibraries({root}, 0, 2, {}, nullptr, &scan);
    CHECK_EQ(walks, 1u);
    CHECK_EQ(result.items.size(), 1);
    CHECK_EQ(result.files_seen, 1);
    CHECK_EQ(scan.inventory->listings.at(root / "loose").size(), 1);
    CHECK_EQ(ScanDlcLibraries({root}).files_seen, 2);
  }

  BeginCase("extracted Xbox songs work in flat libraries and alongside structured content");
  {
    Scratch s;
    const auto root = fs::canonical(s.base) / "mixed";
    const auto extracted = root / "My songs" / "Extracted Pack";
    const auto installed = root / "45410914" / "00000002" / "Structured Pack";
    const auto ps3 = root / "My songs" / "PS3 Pack";
    const auto incomplete = root / "My songs" / "Incomplete Pack";
    const auto add_metadata = [](const fs::path& package, const char* name) {
      WriteFile(package / "songs" / name, "song metadata");
      WriteFile(package / "songs" / "song" / "song.mogg", "audio");
    };
    for (const auto& package : {extracted, installed, ps3, incomplete}) {
      add_metadata(package, package == installed ? "songs.dtb" : "songs.dta");
    }
    WriteFile(extracted / "songs" / "song" / "song.mid", "MThd");
    WriteFile(installed / "songs" / "song" / "song.mid", "MThd");
    WriteFile(ps3 / "songs" / "song" / "song.mid", "MThd");
    WriteFile(ps3 / "songs" / "song" / "gen" / "song_keep.png_ps3", "art");
    WritePackage(root / "loose-con", "CON ", kRb3TitleId, kSavedGame);

    const auto supplementary = ScanDlcLibraries({}, 0, 1, root);
    CHECK_EQ(supplementary.items.size(), 1);
    if (supplementary.items.size() == 1) {
      const auto& item = supplementary.items.front();
      CHECK_TRUE(item.host_path == extracted);
      CHECK_EQ(item.title_id, kRb3TitleId);
      CHECK_EQ(item.content_type, kMarketplace);
      CHECK_TRUE(item.file_name.starts_with("xdir_"));
    }
    CHECK_EQ(supplementary.files_seen, 0);

    const auto cache = s.base / "identities.cache";
    const auto flat = ScanDlcLibrariesCached({root, extracted}, cache, 0, 1, nullptr, root);
    CHECK_EQ(flat.items.size(), 2);
    CHECK_TRUE(FindItem(flat, kRb3TitleId, kMarketplace, "loose-con") != nullptr);
    if (supplementary.items.size() == 1) {
      CHECK_TRUE(FindItem(flat, kRb3TitleId, kMarketplace,
                          supplementary.items.front().file_name) != nullptr);
    }
    CHECK_TRUE(LooksLikeExtractedXboxDlc(installed));

    // A standalone extracted package is a valid root. Removing the pair takes
    // it out of the next discovery even when the flat STFS cache is current.
    CHECK_EQ(ScanDlcLibraries({extracted}).items.size(), 1);
    fs::remove(extracted / "songs" / "song" / "song.mid");
    const auto missing = ScanDlcLibrariesCached({root}, cache, 0, 1, nullptr, root);
    CHECK_EQ(missing.items.size(), 1);
    CHECK_TRUE(FindItem(missing, kRb3TitleId, kMarketplace, "loose-con") != nullptr);
  }

  BeginCase("a refresh includes a new download root alongside the existing library");
  {
    Scratch s;
    const fs::path first = s.base / "first";
    const fs::path second = s.base / "second";
    const fs::path downloads = s.base / "downloads";
    const fs::path cache = s.base / "identity-cache";
    const std::vector roots{first, second, downloads};
    WritePackage(first / "one", "CON ", kRb3TitleId, kSavedGame);
    WritePackage(second / "two", "CON ", kRb2TitleId, kSavedGame);

    const auto scan = ScanDlcLibrariesCached(roots, cache);
    CHECK_EQ(scan.items.size(), 2);
    CHECK_EQ(scan.rejected.size(), 1);
    CHECK_TRUE(FindRejected(scan, "downloads") != nullptr);

    WritePackage(downloads / "new-download", "CON ", kRb3TitleId, kMarketplace);
    const auto refreshed = ScanDlcLibrariesCached(roots, cache);
    CHECK_EQ(refreshed.items.size(), 3);
    CHECK_TRUE(FindItem(refreshed, kRb3TitleId, kMarketplace, "one") != nullptr);
    CHECK_TRUE(FindItem(refreshed, kRb2TitleId, kMarketplace, "two") != nullptr);
    CHECK_TRUE(FindItem(refreshed, kRb3TitleId, kMarketplace, "new-download") != nullptr);
  }

  BeginCase("a name fits the guest's field, and a long one keeps a readable prefix");
  {
    PackageIdentity identity{kRb3TitleId, kSavedGame};
    std::set<std::string> used;

    const std::string short_name = "Adele - Skyfall";
    CHECK_TRUE(UniqueLibraryFileName(short_name, identity, &used) == short_name);

    const std::string long_name =
        "Panic at the Disco - Lying Is The Most Fun A Girl Can Have Without Taking Her Clothes Off";
    const std::string shortened = UniqueLibraryFileName(long_name, identity, &used);
    CHECK_TRUE(shortened.size() <= kMaxContentFileName);
    CHECK_TRUE(shortened.rfind("Panic at the Disco", 0) == 0);
    CHECK_TRUE(shortened.find('~') != std::string::npos);
    // Deterministic: the same package gets the same name on the next boot.
    std::set<std::string> again;
    CHECK_TRUE(UniqueLibraryFileName(long_name, identity, &again) == shortened);

    // A duplicate short name cannot be handed out twice.
    const std::string second = UniqueLibraryFileName(short_name, identity, &used);
    CHECK_TRUE(second != short_name);
    CHECK_TRUE(second.size() <= kMaxContentFileName);
  }

  BeginCase("names are unique within a title/content-type group, not across the library");
  {
    Scratch s;
    WritePackage(s.base / "A" / "same-name", "CON ", kRb3TitleId, kSavedGame);
    WritePackage(s.base / "B" / "same-name", "CON ", kRb3TitleId, kSavedGame);
    // Same name, different group: it keeps its plain name.
    WritePackage(s.base / "C" / "same-name", "CON ", kRb2TitleId, kSavedGame);

    const LibraryScanResult scan = ScanDlcLibraries({s.base});
    CHECK_EQ(scan.items.size(), 3);
    std::set<std::string> rb3_names;
    std::size_t rb2_plain = 0;
    for (const auto& item : scan.items) {
      CHECK_TRUE(item.file_name.size() <= kMaxContentFileName);
      if (item.title_id == kRb3TitleId) {
        rb3_names.insert(item.file_name);
      } else if (item.file_name == "same-name") {
        ++rb2_plain;
      }
    }
    CHECK_EQ(rb3_names.size(), 2);
    CHECK_EQ(rb2_plain, 1);
  }

  BeginCase("a truncated UTF-8 sequence is never a name");
  {
    // "São Paulo" is what one of the real packages ends with; a prefix cut through the
    // ã would hand the guest a byte string that is not text.
    const std::string name =
        "Linkin Park - Somewhere I Belong - Unshatter Film Soundtrack - Live in S\u00e3o Paulo";
    const std::string prefix = TruncateUtf8(name, 32);
    CHECK_TRUE(prefix.size() <= 32);
    CHECK_TRUE(name.rfind(prefix, 0) == 0);
    // No dangling lead byte: the last byte is not the start of a multi-byte sequence.
    const unsigned char last = static_cast<unsigned char>(prefix.back());
    CHECK_FALSE((last & 0x80) != 0 && (last & 0xC0) != 0x80);
  }

  BeginCase("a content type is parsed as 8 hex digits");
  {
    uint32_t value = 0;
    CHECK_TRUE(ParseHex32("00000002", &value));
    CHECK_EQ(value, 0x00000002u);
    CHECK_TRUE(ParseHex32("00009000", &value));
    CHECK_EQ(value, 0x00009000u);
    CHECK_TRUE(ParseHex32("45410914", &value));
    CHECK_EQ(value, 0x45410914u);
    // Lower case is the same number, because it is a value and not a directory name.
    CHECK_TRUE(ParseHex32("0000000a", &value));
    CHECK_EQ(value, 0x0000000Au);
    CHECK_FALSE(ParseHex32("", &value));
    CHECK_FALSE(ParseHex32("0000000G", &value));
    CHECK_FALSE(ParseHex32("0x02", &value));
    CHECK_FALSE(ParseHex32("123456789", &value));  // wider than the field
    // Fewer digits are the same value, because a content type is a number.
    CHECK_TRUE(ParseHex32("2", &value));
    CHECK_EQ(value, 0x00000002u);
  }

  BeginCase("the content type a library package is presented under");
  {
    // A saved-game package becomes marketplace content, and nothing else moves.
    CHECK_EQ(LibraryContentType(kSavedGame, 0), kMarketplaceContentType);
    CHECK_EQ(LibraryContentType(kMarketplace, 0), kMarketplaceContentType);
    CHECK_EQ(LibraryContentType(0x00009000u, 0), 0x00009000u);
    // An explicit type replaces the answer for everything, including a package that is
    // already that type and one the adaptation would have moved.
    CHECK_EQ(LibraryContentType(kSavedGame, 0x00009000u), 0x00009000u);
    CHECK_EQ(LibraryContentType(kMarketplace, kSavedGame), kSavedGame);

    Scratch s;
    // A custom-song folder: saved-game packages the title enumerates but never lists.
    WritePackage(s.base / "Adele - Skyfall", "CON ", kRb3TitleId, kSavedGame);
    WritePackage(s.base / "ACDC - Back in Black", "CON ", kRb3TitleId, kSavedGame);
    // A marketplace package the adaptation must leave alone, and one of a type that is
    // neither.
    WritePackage(s.base / "Rock Band 1" / "Green Day Rock Band", "LIVE", kRb1TitleId,
                 kMarketplace);
    WritePackage(s.base / "Blitz" / "jumpsuit", "LIVE", kBlitzTitleId, 0x00009000);

    const LibraryScanResult scan = ScanDlcLibraries({s.base});
    CHECK_EQ(scan.items.size(), 4);
    CHECK_EQ(scan.adapted_saved_games, 2);
    CHECK_TRUE(FindItem(scan, kRb3TitleId, kMarketplace, "Adele - Skyfall") != nullptr);
    CHECK_TRUE(FindItem(scan, kRb1TitleId, kMarketplace, "Green Day Rock Band") != nullptr);
    CHECK_TRUE(FindItem(scan, kBlitzTitleId, 0x00009000, "jumpsuit") != nullptr);
    CHECK_TRUE(FindItem(scan, kRb3TitleId, kSavedGame, "Adele - Skyfall") == nullptr);

    // Forced to one type: every item moves there, and the names are unchanged (a name
    // is the package's identity, not a property of the group).
    const LibraryScanResult forced = ScanDlcLibraries({s.base}, kMarketplace);
    CHECK_EQ(forced.items.size(), 4);
    CHECK_EQ(forced.adapted_saved_games, 0);  // nothing was adapted, everything forced
    CHECK_TRUE(FindItem(forced, kBlitzTitleId, kMarketplace, "jumpsuit") != nullptr);
    CHECK_TRUE(FindItem(forced, kBlitzTitleId, 0x00009000, "jumpsuit") == nullptr);
    CHECK_EQ(forced.rejected.size(), 0);
  }

  BeginCase("the cvar value splits on ';' and ignores empty entries");
  {
    const std::vector<std::string> parts =
        SplitPathList(" ; D:\\Songs ;D:\\Elsewhere; ");
    CHECK_EQ(parts.size(), 2);
    CHECK_TRUE(parts[0] == "D:\\Songs");
    CHECK_TRUE(parts[1] == "D:\\Elsewhere");
    CHECK_EQ(SplitPathList("").size(), 0);
    CHECK_EQ(SplitPathList("   ").size(), 0);
  }

  BeginCase("what is scanned is what the hook hands the content manager");
  {
    Scratch s;
    WritePackage(s.base / "Adele - Skyfall", "CON ", kRb3TitleId, kSavedGame);
    const LibraryScanResult scan = ScanDlcLibraries({s.base});
    CHECK_EQ(scan.items.size(), 1);
    if (!scan.items.empty()) {
      CHECK_TRUE(scan.items[0].host_path == s.base / "Adele - Skyfall");
      CHECK_TRUE(fs::is_regular_file(scan.items[0].host_path));
    }
  }

  BeginCase("the thread count cannot change the answer");
  {
    Scratch s;
    // Past kMinParallelScanFiles, so the pool actually runs; long names that force the
    // hash suffix, and duplicate names that force a rename, so the assignment order is
    // observable in the result rather than only in the counters.
    for (uint32_t i = 0; i < kMinParallelScanFiles + 9; ++i) {
      WritePackage(s.base / "songs" / ("Panic at the Disco - Lying Is The Most Fun A Girl " +
                                       std::to_string(i)),
                   "CON ", kRb3TitleId, kSavedGame);
    }
    WritePackage(s.base / "same" / "dupe", "CON ", kRb2TitleId, kSavedGame);
    WritePackage(s.base / "other" / "dupe", "CON ", kRb2TitleId, kSavedGame);
    WriteFile(s.base / "notes.txt", "not a container");
    // A container the walk cannot file: no title id, and one too short to mount.
    WritePackage(s.base / "broken", "LIVE", 0, kMarketplace);
    WriteFile(s.base / "truncated", "CON \x00\x00\x00\x00");

    const LibraryScanResult one = ScanDlcLibraries({s.base}, 0, 1);
    const LibraryScanResult many = ScanDlcLibraries({s.base}, 0, 4);
    CHECK_TRUE(one.items.size() >= kMinParallelScanFiles);
    CHECK_EQ(one.items.size(), many.items.size());
    CHECK_EQ(one.files_seen, many.files_seen);
    CHECK_EQ(one.other_files, many.other_files);
    CHECK_EQ(one.adapted_saved_games, many.adapted_saved_games);
    CHECK_EQ(one.rejected.size(), many.rejected.size());

    // Compared as sets, because the walk order is the filesystem's; what the thread
    // count could disturb is *which* packages are listed and under which name, and
    // which uploads are rejected. A lost or reassigned name fails here.
    const auto items_of = [](const LibraryScanResult& scan) {
      std::set<std::string> keys;
      for (const auto& item : scan.items) {
        keys.insert(item.host_path.generic_string() + "|" + item.file_name + "|" +
                    std::to_string(item.title_id) + "|" + std::to_string(item.content_type));
      }
      return keys;
    };
    const auto rejected_of = [](const LibraryScanResult& scan) {
      std::set<std::string> keys;
      for (const auto& rejected : scan.rejected) {
        keys.insert(rejected.entry + "|" + rejected.reason);
      }
      return keys;
    };
    CHECK_TRUE(items_of(one) == items_of(many));
    CHECK_TRUE(rejected_of(one) == rejected_of(many));

    // And the default (a pool, on a machine with cores) answers the same again.
    const LibraryScanResult automatic = ScanDlcLibraries({s.base});
    CHECK_TRUE(items_of(automatic) == items_of(one));
    CHECK_TRUE(rejected_of(automatic) == rejected_of(one));
  }

  BeginCase("a second boot reuses unchanged headers, but changed files are read again");
  {
    Scratch s;
    const fs::path library = s.base / "library";
    const fs::path cache = s.base / "identities.cache";
    const fs::path one = library / "song-one";
    const fs::path two = library / "song-two";
    WritePackage(one, "CON ", kRb3TitleId, kSavedGame);
    WritePackage(two, "LIVE", kRb2TitleId, kMarketplace);
    WriteFile(library / "notes.txt", "not a package");

    DlcHeaderScanProgress progress;
    LibraryScanCacheStats cold_stats;
    const LibraryScanResult cold = ScanDlcLibrariesCached({library}, cache, 0, 4, &cold_stats, {}, &progress);
    CHECK_FALSE(cold_stats.loaded);
    CHECK_TRUE(cold_stats.saved);
    CHECK_EQ(cold_stats.read, 3);
    CHECK_EQ(cold.items.size(), 2);
    CHECK_EQ(progress.checked.load(), 3u);
    CHECK_EQ(progress.total.load(), 3u);

    LibraryScanCacheStats warm_stats;
    const LibraryScanResult warm = ScanDlcLibrariesCached({library}, cache, 0, 4, &warm_stats, {}, &progress);
    CHECK_TRUE(warm_stats.loaded);
    CHECK_EQ(warm_stats.reused, 3);
    CHECK_EQ(warm_stats.read, 0);
    CHECK_EQ(progress.checked.load(), 3u);
    CHECK_EQ(progress.total.load(), 3u);
    CHECK_EQ(warm.items.size(), cold.items.size());
    CHECK_EQ(warm.other_files, cold.other_files);
    CHECK_TRUE(FindItem(warm, kRb3TitleId, kMarketplace, "song-one") != nullptr);
    CHECK_TRUE(FindItem(warm, kRb2TitleId, kMarketplace, "song-two") != nullptr);

    // Same length, new title, later mtime: the directory still sees one file but
    // its cached identity must no longer determine which title gets the song.
    const auto old_time = fs::last_write_time(one);
    WritePackage(one, "CON ", kRb1TitleId, kSavedGame);
    fs::last_write_time(one, old_time + std::chrono::seconds(2));
    LibraryScanCacheStats changed_stats;
    const LibraryScanResult changed =
        ScanDlcLibrariesCached({library}, cache, 0, 4, &changed_stats);
    CHECK_TRUE(changed_stats.loaded);
    CHECK_EQ(changed_stats.reused, 2);
    CHECK_EQ(changed_stats.read, 1);
    CHECK_TRUE(FindItem(changed, kRb1TitleId, kMarketplace, "song-one") != nullptr);
    CHECK_TRUE(FindItem(changed, kRb3TitleId, kMarketplace, "song-one") == nullptr);

    // The cache stores the raw content type, so a changed presentation override
    // applies on a hit without reading or rewriting the package.
    LibraryScanCacheStats forced_stats;
    const LibraryScanResult forced =
        ScanDlcLibrariesCached({library}, cache, 0x00009000u, 4, &forced_stats);
    CHECK_EQ(forced_stats.reused, 3);
    CHECK_EQ(forced_stats.read, 0);
    CHECK_TRUE(FindItem(forced, kRb1TitleId, 0x00009000u, "song-one") != nullptr);

    fs::remove(two);
    WritePackage(library / "song-three", "CON ", kBlitzTitleId, kSavedGame);
    LibraryScanCacheStats changed_tree_stats;
    const LibraryScanResult changed_tree =
        ScanDlcLibrariesCached({library}, cache, 0, 4, &changed_tree_stats);
    CHECK_EQ(changed_tree_stats.reused, 2);
    CHECK_EQ(changed_tree_stats.read, 1);
    CHECK_EQ(changed_tree.items.size(), 2);
    CHECK_TRUE(FindItem(changed_tree, kRb2TitleId, kMarketplace, "song-two") == nullptr);
    CHECK_TRUE(FindItem(changed_tree, kBlitzTitleId, kMarketplace, "song-three") != nullptr);
  }

  BeginCase("a corrupt cache falls back to the package headers");
  {
    Scratch s;
    const fs::path library = s.base / "library";
    const fs::path cache = s.base / "identities.cache";
    WritePackage(library / "song", "CON ", kRb3TitleId, kSavedGame);
    LibraryScanCacheStats first;
    ScanDlcLibrariesCached({library}, cache, 0, 1, &first);
    CHECK_TRUE(first.saved);
    WriteFile(cache, "broken cache data");

    LibraryScanCacheStats recovered;
    const LibraryScanResult result =
        ScanDlcLibrariesCached({library}, cache, 0, 1, &recovered);
    CHECK_FALSE(recovered.loaded);
    CHECK_EQ(recovered.read, 1);
    CHECK_TRUE(recovered.saved);
    CHECK_TRUE(FindItem(result, kRb3TitleId, kMarketplace, "song") != nullptr);
  }

  BeginCase("parallel header readers and cache hits keep the same library");
  {
    Scratch s;
    const fs::path library = s.base / "library";
    const fs::path cache = s.base / "identities.cache";
    for (std::size_t i = 0; i < kMinParallelScanFiles + 4; ++i)
      WritePackage(library / ("song-" + std::to_string(i)), "CON ", kRb3TitleId,
                   kSavedGame);
    LibraryScanCacheStats cold_stats;
    const LibraryScanResult cold = ScanDlcLibrariesCached({library}, cache, 0, 4, &cold_stats);
    CHECK_EQ(cold_stats.read, kMinParallelScanFiles + 4);
    LibraryScanCacheStats warm_stats;
    const LibraryScanResult warm = ScanDlcLibrariesCached({library}, cache, 0, 4, &warm_stats);
    CHECK_EQ(warm_stats.reused, kMinParallelScanFiles + 4);
    CHECK_EQ(warm_stats.read, 0);
    CHECK_EQ(warm.items.size(), cold.items.size());
    for (const LibraryItem& item : cold.items) {
      const auto* warm_item = FindItem(warm, item.title_id, item.content_type, item.file_name);
      CHECK_TRUE(warm_item != nullptr);
      if (warm_item) CHECK_TRUE(warm_item->GuestFileName() == item.GuestFileName());
    }
  }

  BeginCase("replacing a flat package changes only its guest song-cache key");
  {
    Scratch s;
    const auto library = s.base / "library";
    const auto replaced = library / "A replacement with the same package filename";
    const auto unchanged = library / "Unchanged song";
    const auto cache = s.base / "identities.cache";
    WritePackage(replaced, "CON ", kRb3TitleId, kSavedGame);
    WritePackage(unchanged, "CON ", kRb3TitleId, kSavedGame);
    const auto initial = ScanDlcLibrariesCached({library}, cache, 0, 1);
    const auto before = fs::last_write_time(replaced);
    WritePackage(replaced, "CON ", kRb3TitleId, kSavedGame);
    fs::last_write_time(replaced, before + std::chrono::seconds(4));
    const auto refresh = ScanDlcLibraries({library}, 0, 1);
    LibraryScanCacheStats boot_stats;
    const auto reboot = ScanDlcLibrariesCached({library}, cache, 0, 1, &boot_stats);
    CHECK_EQ(boot_stats.read, size_t{1});
    CHECK_EQ(boot_stats.reused, size_t{1});
    for (const auto& item : initial.items) {
      const auto* after_refresh = FindItem(refresh, item.title_id, item.content_type, item.file_name);
      const auto* after_reboot = FindItem(reboot, item.title_id, item.content_type, item.file_name);
      CHECK_TRUE(after_refresh && after_reboot);
      if (!after_refresh || !after_reboot) continue;
      CHECK_TRUE(after_refresh->GuestFileName() == after_reboot->GuestFileName());
      CHECK_TRUE(after_reboot->GuestFileName().size() <= 30);
      CHECK_EQ(after_reboot->GuestFileName() != item.GuestFileName(), item.host_path == replaced);
    }
  }

  BeginCase("deep refresh changes a same-stamp guest key and persists it across scans");
  {
    Scratch s;
    const auto library = s.base / "library";
    const auto replaced = library / "replacement";
    const auto unchanged = library / "unchanged";
    const auto cache = s.base / "identities.cache";
    WritePackage(replaced, "CON ", kRb3TitleId, kSavedGame, 'a');
    WritePackage(unchanged, "CON ", kRb3TitleId, kSavedGame);
    const auto initial = ScanDlcLibrariesCached({library}, cache, 0, 1);
    const auto write_time = fs::last_write_time(replaced);
    const auto size = fs::file_size(replaced);
    WritePackage(replaced, "CON ", kRb3TitleId, kSavedGame, 'b');
    fs::last_write_time(replaced, write_time);
    CHECK_EQ(fs::file_size(replaced), size);
    CHECK_TRUE(fs::last_write_time(replaced) == write_time);

    const auto find = [](const LibraryScanResult& scan, const fs::path& path) {
      return FindItem(scan, kRb3TitleId, kMarketplace, Utf8FileName(path));
    };
    int legacy_checks = 0;
    const auto rescan = [&] {
      return RescanDlcLibraries({library}, cache, 0, 1, nullptr, {},
                                [&](const fs::path&) { ++legacy_checks; return false; });
    };
    LibraryScanCacheStats before_stats;
    const auto before = ScanDlcLibrariesCached({library}, cache, 0, 1, &before_stats);
    CHECK_EQ(before_stats.read, size_t{0});
    CHECK_TRUE(find(initial, replaced) && find(before, replaced));
    if (!find(initial, replaced) || !find(before, replaced)) return Finish();
    CHECK_TRUE(find(initial, replaced)->GuestFileName() == find(before, replaced)->GuestFileName());

    const auto refreshed = rescan();
    LibraryScanCacheStats warm_stats;
    const auto warm = ScanDlcLibrariesCached({library}, cache, 0, 1, &warm_stats);
    const auto again = rescan();
    CHECK_EQ(warm_stats.read, size_t{0});
    CHECK_EQ(legacy_checks, 0);
    for (const auto& item : initial.items) {
      const auto* newer = find(refreshed, item.host_path);
      const auto* reused = find(warm, item.host_path);
      const auto* repeated = find(again, item.host_path);
      CHECK_TRUE(newer && reused && repeated);
      if (!newer || !reused || !repeated) continue;
      CHECK_TRUE(newer->file_name == item.file_name);
      CHECK_TRUE(newer->GuestFileName() == reused->GuestFileName());
      CHECK_TRUE(newer->GuestFileName() == repeated->GuestFileName());
      CHECK_TRUE(newer->GuestFileName().size() <= 30);
      CHECK_EQ(newer->GuestFileName() != item.GuestFileName(), item.host_path == replaced);
    }
  }

  BeginCase("a legacy snapshot keeps its warm keys and migrates only verified unchanged keys");
  {
    Scratch s;
    const auto library = s.base / "library";
    const auto first = library / "first";
    const auto second = library / "second";
    const auto cache = s.base / "identities.cache";
    WritePackage(first, "CON ", kRb3TitleId, kSavedGame);
    WritePackage(second, "CON ", kRb3TitleId, kSavedGame);
    std::string legacy(detail::kLegacyIdentityCacheMagic);
    detail::AppendU32(&legacy, 2);
    for (const auto& path : {first, second}) {
      const auto key = detail::CacheKey(path);
      detail::AppendU32(&legacy, static_cast<uint32_t>(key.size()));
      legacy += key;
      detail::AppendU64(&legacy, fs::file_size(path));
      detail::AppendU64(&legacy, fs::last_write_time(path).time_since_epoch().count());
      detail::AppendU32(&legacy, static_cast<uint32_t>(PackageIdentityResult::kRead));
      detail::AppendU32(&legacy, kRb3TitleId);
      detail::AppendU32(&legacy, kSavedGame);
    }
    detail::AppendU64(&legacy, CacheChecksum(legacy));
    WriteFile(cache, legacy);

    LibraryScanCacheStats stats;
    const auto warm = ScanDlcLibrariesCached({library}, cache, 0, 1, &stats);
    CHECK_EQ(stats.reused, size_t{2});
    CHECK_TRUE(!stats.saved);
    int confirmed = 0;
    const auto fresh = RescanDlcLibraries({library}, cache, 0, 1, &stats, {},
        [&](const fs::path& path) { ++confirmed; return path == first; });
    CHECK_EQ(confirmed, 2);
    CHECK_TRUE(stats.saved);
    for (const auto& item : warm.items) {
      const auto* migrated = FindItem(fresh, item.title_id, item.content_type, item.file_name);
      CHECK_TRUE(migrated != nullptr);
      if (migrated) CHECK_EQ(migrated->GuestFileName() == item.GuestFileName(), item.host_path == first);
    }
  }

  return Finish();
}
