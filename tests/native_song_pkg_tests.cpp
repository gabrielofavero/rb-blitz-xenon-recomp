// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/native_song_pkg.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <excrypt.h>

namespace {

using namespace rb_blitz::test;
using rb_blitz::fs::NativeSongPkg;
namespace fs = std::filesystem;

constexpr size_t kDataOffset = 0x100;
constexpr size_t kRecordSize = 32;
constexpr std::string_view kContentId = "UP0000-BLUS30463_00-TESTFIXTURE00000";

struct Item {
  std::string_view name;
  std::string_view data;
  uint32_t type = 3;
};

void Number(std::string& bytes, size_t offset, size_t width, uint64_t value) {
  for (size_t i = 0; i < width; ++i) {
    bytes[offset + width - 1 - i] = static_cast<char>(value & 0xff);
    value >>= 8;
  }
}

void Encrypt(std::string& file, bool finalized) {
  constexpr std::array<uint8_t, 16> package_key{
      0x2e, 0x7b, 0x71, 0xd7, 0xc9, 0xc9, 0xa1, 0x4e,
      0xa3, 0x22, 0x1f, 0x18, 0x88, 0x28, 0xb8, 0xf8};
  alignas(16) EXCRYPT_AES_STATE aes;
  if (finalized) ExCryptAesKey(&aes, package_key.data());
  std::string block(64, '\0');
  block.replace(0, 32, "ABCDEFGHABCDEFGH1234567812345678");
  file.replace(0x60, 16, "ABCDEFGH12345678");
  // A carry crosses the low 64 bits just after the first block.
  Number(file, 0x70, 8, 0x1020304050607080);
  Number(file, 0x78, 8, UINT64_MAX);
  for (size_t offset = kDataOffset; offset < file.size(); offset += 16) {
    const auto index = (offset - kDataOffset) / 16;
    std::array<uint8_t, 16> mask;
    if (finalized) {
      Number(block, 0, 8, 0x1020304050607080ULL + (index != 0));
      Number(block, 8, 8, UINT64_MAX + index);
      ExCryptAesEcb(&aes, reinterpret_cast<const uint8_t*>(block.data()), mask.data(), 1);
    } else {
      Number(block, 56, 8, index);
      ExCryptSha(reinterpret_cast<const uint8_t*>(block.data()), block.size(), nullptr, 0,
                 nullptr, 0, mask.data(), mask.size());
    }
    for (size_t i = 0; i < std::min<size_t>(16, file.size() - offset); ++i) {
      file[offset + i] = static_cast<char>(static_cast<uint8_t>(file[offset + i]) ^ mask[i]);
    }
  }
}

std::string MakePkg(std::span<const Item> items, bool finalized = false, bool overlap = false) {
  const auto index_size = items.size() * kRecordSize;
  std::string data(index_size, '\0');
  for (size_t i = 0; i < items.size(); ++i) {
    const auto& item = items[i];
    Number(data, i * kRecordSize, 4, data.size());
    Number(data, i * kRecordSize + 4, 4, item.name.size());
    data += item.name;
    Number(data, i * kRecordSize + 8, 8, overlap && i == 0 ? index_size : data.size());
    Number(data, i * kRecordSize + 16, 8, item.data.size());
    Number(data, i * kRecordSize + 24, 4, 0x80000000 | item.type);
    data += item.data;
  }
  std::string package(kDataOffset, '\0');
  Number(package, 0, 4, 0x7f504b47);
  Number(package, 4, 2, finalized ? 0x8000 : 0);
  Number(package, 6, 2, 1);
  Number(package, 8, 4, 0xc0);
  Number(package, 16, 4, 0x40);
  Number(package, 20, 4, items.size());
  Number(package, 24, 8, kDataOffset + data.size());
  Number(package, 32, 8, kDataOffset);
  Number(package, 40, 8, data.size());
  package.replace(48, kContentId.size(), kContentId);
  package += data;
  Encrypt(package, finalized);
  return package;
}

std::string ReadFile(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), {}};
}

void WriteFile(const fs::path& path, std::string_view bytes) {
  std::ofstream output(path, std::ios::binary);
  output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

}  // namespace

int main() {
  const auto root = fs::temp_directory_path() /
                    ("rb_blitz_pkg_" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directory(root);
  const auto source = root / "fixture.pkg";
  const auto staged = root / "staged.mogg";
  std::string payload(131081, '\0');
  for (size_t i = 0; i < payload.size(); ++i) {
    payload[i] = static_cast<char>((i * 19 + (i >> 8)) & 0xff);
  }
  constexpr std::string_view kMetadataName = "USRDIR/fixture/songs/songs.dta";
  constexpr std::string_view kMoggName = "USRDIR/fixture/songs/first/first.mogg";
  const std::array items{Item{"/USRDIR", {}, 4}, Item{kMetadataName, "metadata"},
                         Item{kMoggName, payload}};

  BeginCase("PS3 package revisions expose bounded, seekable entries");
  std::string error;
  for (bool finalized : {false, true}) {
    const auto package_bytes = MakePkg(items, finalized);
    WriteFile(source, package_bytes);
    auto package = NativeSongPkg::Open(source, error);
    CHECK_TRUE(package.has_value());
    CHECK_TRUE(error.empty());
    if (!package || package->entries().size() != 2) {
      CHECK_TRUE(false);
      continue;
    }
    CHECK_TRUE(package->finalized() == finalized);
    CHECK_TRUE(package->content_id() == kContentId);
    CHECK_TRUE(package->entries().front().name == kMetadataName);
    const auto& audio = package->entries().back();
    CHECK_TRUE(audio.name == kMoggName && audio.size == payload.size());
    std::array<uint8_t, 37> slice;
    for (size_t offset : {0, 15, 37, 65529, 131000}) {
      CHECK_TRUE(package->Read(audio, offset, slice, error));
      CHECK_TRUE(std::string_view(reinterpret_cast<const char*>(slice.data()), slice.size()) ==
                 std::string_view(payload).substr(offset, slice.size()));
    }
    CHECK_TRUE(package->Read(audio, audio.size, {}, error));
    CHECK_FALSE(package->Read(audio, audio.size - 1, slice, error));
    CHECK_FALSE(package->Read(audio, UINT64_MAX, slice, error));
    auto invalid_entry = audio;
    ++invalid_entry.size;
    CHECK_FALSE(package->Read(invalid_entry, 0, slice, error));
    CHECK_TRUE(package->Stage(audio, staged, error));
    CHECK_TRUE(ReadFile(staged) == payload);
    CHECK_FALSE(package->Stage(audio, staged, error));
    CHECK_FALSE(package->Stage(audio, source, error));
    CHECK_TRUE(ReadFile(staged) == payload);
    CHECK_TRUE(ReadFile(source) == package_bytes);
    fs::remove(staged);

    std::stop_source stopped;
    stopped.request_stop();
    CHECK_FALSE(package->Stage(audio, staged, error, stopped.get_token()));
    CHECK_FALSE(fs::exists(staged));
    CHECK_FALSE(NativeSongPkg::Open(source, error, stopped.get_token()).has_value());
  }

  BeginCase("Malformed PKG headers, ranges and paths are isolated");
  const std::array invalid_paths{
      "../../escape", "//USRDIR/file", "USRDIR//file", "USRDIR/file.", "USRDIR/file ",
      "USRDIR/aux.txt", "USRDIR/file:stream", "USRDIR\\file", "USRDIR/../file",
  };
  std::vector<std::string> invalid;
  for (const auto path : invalid_paths) invalid.push_back(MakePkg(std::array{Item{path, "bytes"}}));
  invalid.push_back(MakePkg(std::array{Item{"Foo", "bytes"}, Item{"foo", "bytes"}}));
  invalid.push_back(MakePkg(std::array{Item{"foo", "bytes"}, Item{"foo/bar", "bytes"}}));
  invalid.push_back(MakePkg(std::array{Item{"Foo/a", "bytes"}, Item{"foo/b", "bytes"}}));
  invalid.push_back(MakePkg(std::array{Item{"dir", "bytes", 4}}));
  invalid.push_back(MakePkg(std::array{Item{"file", "bytes", 7}}));
  invalid.push_back(MakePkg(std::array{Item{"file", "bytes"}}, false, true));
  invalid.push_back(MakePkg(items).substr(0, 0x80));
  for (const auto& [offset, value] : std::array<std::pair<size_t, char>, 4>{{
           {0, ' '}, {4, 1}, {7, 2}, {0x14, 0x7f}}}) {
    auto bytes = MakePkg(items);
    bytes[offset] = value;
    invalid.push_back(std::move(bytes));
  }
  for (const auto& bytes : invalid) {
    WriteFile(source, bytes);
    CHECK_FALSE(NativeSongPkg::Open(source, error).has_value());
    CHECK_FALSE(error.empty());
  }
  fs::remove(source);
  fs::remove(root);
  return Finish();
}
