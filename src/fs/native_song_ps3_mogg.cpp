// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_ps3_mogg.h"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <memory>
#include <span>
#include <vector>

#include "hooks/crypto_keytable.h"

extern "C" {
#include <rijndael.h>
}

namespace rb_blitz::fs {
namespace {

using Block = std::array<uint8_t, 16>;
constexpr uint32_t kHeaderSize = 20;
constexpr uint32_t kMaxHeaderSize = 60000;
constexpr std::streamoff kMaxMoggSize = 256 * 1024 * 1024;
constexpr Block kVersion11StreamKey{0x37, 0xb2, 0xe2, 0xb9, 0x1c, 0x74, 0xfa, 0x9e,
                                    0x38, 0x81, 0x08, 0xea, 0x36, 0x23, 0xdb, 0xe4};
// The six stream seeds decoded from the guest's MOGG key table at 0x82076598.
constexpr std::array<Block, 6> kStreamSeeds{{
    {0xf4, 0xb0, 0x74, 0x1a, 0x99, 0x83, 0x3c, 0x0e, 0x29, 0x36, 0x0c, 0x2f, 0xa0, 0xf1, 0xea, 0x13},
    {0xdf, 0x60, 0x0c, 0xcc, 0x86, 0x92, 0x4f, 0x59, 0x91, 0xce, 0x09, 0x40, 0x94, 0x40, 0x46, 0x58},
    {0x78, 0x43, 0xa6, 0x1c, 0x73, 0x97, 0x19, 0xf8, 0x63, 0x56, 0x05, 0x34, 0x24, 0x49, 0xe4, 0xe2},
    {0xa4, 0x22, 0x2a, 0x5c, 0x8c, 0xb3, 0xb9, 0xaa, 0xfd, 0x01, 0x13, 0x73, 0x6b, 0x4f, 0xa1, 0x38},
    {0x11, 0x00, 0x45, 0x8a, 0x20, 0x90, 0xd9, 0x88, 0x4f, 0xe0, 0x8e, 0x6c, 0x24, 0xd4, 0xa8, 0x6f},
    {0xca, 0xc0, 0x8c, 0x4c, 0x04, 0x55, 0x2e, 0x4d, 0x2e, 0x3b, 0xab, 0x4c, 0xa9, 0x8f, 0x8a, 0xf9},
}};

uint32_t ReadWord(std::span<const uint8_t> bytes) {
  return uint32_t(bytes[0]) | uint32_t(bytes[1]) << 8 | uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
}

void SetWord(std::span<uint8_t> bytes, uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
}

bool Read(std::ifstream& in, std::span<uint8_t> bytes) {
  return bool(in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
}

bool Write(std::ofstream& out, std::span<const uint8_t> bytes) {
  return bool(out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
}

constexpr uint32_t AdvanceSeed(uint32_t seed) { return seed * 0x19660d + 0x3c6ef35f; }

constexpr std::array<uint8_t, 32> ByteOrder(uint32_t seed) {
  std::array<uint8_t, 32> order{};
  uint32_t selected = 0;
  for (auto& value : order) {
    uint32_t bit;
    do {
      seed = AdvanceSeed(seed);
      value = static_cast<uint8_t>((seed >> 2) & 31);
      bit = uint32_t{1} << value;
    } while ((selected & bit) != 0);
    selected |= bit;
  }
  return order;
}

constexpr std::array<uint8_t, 64> ByteOperations() {
  std::array<uint8_t, 64> map{};
  const auto low = ByteOrder(0xd5);
  const auto high = ByteOrder(0x23e);
  for (uint8_t i = 0; i < 32; ++i) {
    map[low[i]] = i;
    map[32 + high[i]] = 32 + i;
  }
  return map;
}

uint8_t ApplyByteOperation(uint8_t operation, uint8_t value, uint8_t operand) {
  // The upper opcode group is an XOR with a rotated byte and two fixed masks.
  struct Masks { uint8_t rotate, set, flip; };
  constexpr std::array<Masks, 32> rules{{
      {3, 0, 0x1f}, {5, 0, 0x07}, {2, 0, 0x3f}, {6, 0, 0x03},
      {2, 0, 0xc0}, {5, 0, 0xf8}, {6, 0, 0xfc}, {3, 0, 0xe0},
      {6, 0, 0x01}, {2, 0, 0x17}, {3, 0, 0x0b}, {5, 0, 0x02},
      {2, 0, 0x0d}, {3, 0, 0x06}, {4, 0, 0x03}, {1, 0, 0x1b},
      {4, 5, 2}, {3, 11, 4}, {5, 2, 1}, {6, 1, 0},
      {1, 27, 36}, {7, 0, 0}, {3, 6, 9}, {5, 1, 2},
      {4, 6, 1}, {5, 3, 0}, {6, 0, 1}, {2, 25, 6},
      {4, 10, 5}, {}, {}, {6, 2, 1},
  }};
  if (operation == 61) return static_cast<uint8_t>(value ^ ((operand << 5) | 31));
  if (operation == 62) return static_cast<uint8_t>(operand ^ ((value << 3) + 7));
  if (operation >= 32) {
    const auto [rotation, set, flip] = rules[operation - 32];
    return operand ^ (std::rotr(value, rotation) | set) ^ flip;
  }
  if (operation >= 14 && operation <= 20) return operand + std::rotr(value, operation - 13);
  if (operation >= 21 && operation <= 27) return operand ^ std::rotr(value, operation - 20);
  const int rotation = operand & 7;
  const int zero_rotation = operand == 0;
  switch (operation) {
    case 0: return value ^ operand;
    case 1: return value + operand;
    case 2: return std::rotr(value, rotation);
    case 3: return std::rotr(value, zero_rotation);
    case 4: return std::rotr(static_cast<uint8_t>(value == 0), zero_rotation);
    case 5: return std::rotr(static_cast<uint8_t>(~value), rotation);
    case 6: return operand ^ (value == 0);
    case 7: return operand + (value == 0);
    case 8: return operand ^ (value + operand);
    case 9: return operand + (value ^ operand);
    case 10: return operand ^ std::rotr(value, zero_rotation);
    case 11: return operand ^ std::rotr(value, rotation);
    case 12: return operand + std::rotr(value, rotation);
    case 13: return operand + std::rotr(value, zero_rotation);
    case 28: return operand ^ (operand + std::rotr(value, 5));
    case 29: return operand ^ (operand + std::rotr(value, 3));
    case 30: return operand + (operand ^ std::rotr(value, 3));
    case 31: return operand + (operand ^ std::rotr(value, 5));
  }
  return value;
}

std::optional<uint32_t> KeyTableOffset(uint32_t version) {
  // The guest's GetEncMethod at 0x823DE070 selects these table entries.
  switch (version) {
    case 12:
    case 13:
      return 0;
    case 14:
      return crypto::kKeySize;
    case 16:
      return 3 * crypto::kKeySize;
    default:
      return {};
  }
}

struct ExtendedCryptoFields {
  uint32_t seed_one = 0;
  uint32_t seed_two = 0;
  std::array<uint8_t, 56> bytes{};

  bool ReadFields(std::ifstream& input) {
    if (!Read(input, bytes)) return false;
    const auto fields = std::span(bytes);
    seed_one = ReadWord(fields);
    seed_two = ReadWord(fields.subspan(8));
    return true;
  }

  Block StreamKey(uint32_t key_table_offset) const {
    const auto fields = std::span(bytes);
    auto key = kStreamSeeds[ReadWord(fields.subspan(48)) % kStreamSeeds.size()];
    constexpr auto operation = ByteOperations();
    const auto low = ByteOrder(seed_two);
    const auto high = ByteOrder(seed_one);
    std::array<uint8_t, 256> transform{};
    // The original profiles select from the low 32 operations using the first seed.
    const bool extended_operations = key_table_offset != 0;
    uint32_t seed = extended_operations ? seed_two : seed_one;
    for (auto& value : transform) {
      const auto index = extended_operations ? (seed >> 2) & 63 : (seed >> 3) & 31;
      value = index < 32 ? operation[low[index]] : operation[32 + high[index - 32]];
      seed = AdvanceSeed(seed);
    }
    for (auto& byte : key) {
      auto value = byte;
      for (size_t i = 0; i < key.size(); i += 2) {
        value = ApplyByteOperation(transform[key[i]], value, key[i + 1]);
      }
      byte = value;
    }

    const auto* keyset = crypto::PlaintextKeyAtOffset(key_table_offset);
    std::array<uint32_t, RKLENGTH(128)> schedule{};
    // ExCrypt's decrypt setup transforms an already expanded schedule.
    rijndaelSetupEncrypt(schedule.data(), keyset, 128);
    const int rounds = rijndaelSetupDecrypt(schedule.data(), keyset, 128);
    Block mask{};
    rijndaelDecrypt(schedule.data(), rounds, fields.subspan(32).data(), mask.data());
    for (size_t i = 0; i < key.size(); ++i) key[i] ^= mask[i];
    return key;
  }

  void FixFirstPage(std::span<uint8_t> page) const {
    if (!std::equal(page.begin(), page.begin() + 4, "HMXA")) return;
    std::copy_n("OggS", 4, page.begin());
    // The masked words straddle the normal Ogg field boundaries.
    auto word_three = page.subspan(12, 4);
    auto word_five = page.subspan(20, 4);
    SetWord(word_three, ReadWord(word_three) ^ std::byteswap(AdvanceSeed(AdvanceSeed(seed_one ^ 0x5c5c5c5c))));
    SetWord(word_five, ReadWord(word_five) ^ std::byteswap(AdvanceSeed(seed_two ^ 0x36363636)));
  }
};

class VorbisCounter {
 public:
  VorbisCounter(const Block& key, const Block& nonce) : counter_(nonce) {
    rijndaelSetupEncrypt(schedule_.data(), key.data(), 128);
  }

  // Call with full blocks except for the final chunk. The CTR counter is little endian.
  void Decode(std::span<uint8_t> bytes) {
    while (!bytes.empty()) {
      Block mask{};
      rijndaelEncrypt(schedule_.data(), NROUNDS(128), counter_.data(), mask.data());
      auto chunk = bytes.first(std::min(bytes.size(), mask.size()));
      for (size_t i = 0; i < chunk.size(); ++i) chunk[i] ^= mask[i];
      for (auto& digit : counter_) if (++digit != 0) break;
      bytes = bytes.subspan(chunk.size());
    }
  }

 private:
  std::array<uint32_t, RKLENGTH(128)> schedule_{};
  Block counter_;
};

struct RemoveStagedFile {
  const std::filesystem::path& path;
  ~RemoveStagedFile() {
    std::error_code ec;
    std::filesystem::remove(path, ec);
  }
};

}  // namespace

std::optional<NativeSongAudioInfo> PrepareNativePs3Mogg(const std::filesystem::path& source,
                                                       const std::filesystem::path& destination,
                                                       std::string& error,
                                                       std::stop_token stop) {
  error.clear();
  const auto fail = [&error](std::string_view reason) -> std::optional<NativeSongAudioInfo> {
    error = reason;
    return {};
  };
  if (stop.stop_requested()) return fail("PS3 MOGG preparation cancelled");
  std::error_code ec;
  const auto source_time = std::filesystem::last_write_time(source, ec);
  if (ec) return fail("cannot inspect PS3 MOGG");
  std::ifstream input(source, std::ios::binary | std::ios::ate);
  const auto size = static_cast<std::streamoff>(input.tellg());
  std::array<uint8_t, kHeaderSize> header{};
  input.seekg(0);
  if (size <= kHeaderSize || size > kMaxMoggSize || !Read(input, header)) {
    return fail("unreadable or oversized PS3 MOGG");
  }
  const auto version = ReadWord(header);
  if (version == 10) return PrepareNativeSongMogg(source, destination, error);
  const auto key_table_offset = KeyTableOffset(version);
  if (version != 11 && !key_table_offset) return fail("unsupported PS3 MOGG version");
  const auto header_size = ReadWord(std::span(header).subspan(4));
  const auto map_version = ReadWord(std::span(header).subspan(8));
  const auto entries = ReadWord(std::span(header).subspan(16));
  const auto map_end = kHeaderSize + uint64_t(entries) * 8;
  Block nonce{};
  ExtendedCryptoFields crypto_fields;
  const auto crypto_size = nonce.size() + (key_table_offset ? crypto_fields.bytes.size() : 0);
  if ((map_version != 15 && map_version != 16) || entries == 0 || header_size > kMaxHeaderSize ||
      header_size != map_end + crypto_size || header_size + 27 >= size) return fail("invalid encrypted PS3 MOGG header");
  std::vector<uint8_t> seek_map(static_cast<size_t>(map_end - kHeaderSize));
  if (!Read(input, seek_map) || !Read(input, nonce)) return fail("truncated PS3 MOGG header");
  if (key_table_offset && !crypto_fields.ReadFields(input)) return fail("truncated PS3 MOGG key header");
  SetWord(header, 10);
  SetWord(std::span(header).subspan(4), static_cast<uint32_t>(map_end));
  SetWord(std::span(header).subspan(8), 16);

  auto decoded = destination;
  decoded += ".decoded";
  if (std::filesystem::symlink_status(decoded, ec).type() != std::filesystem::file_type::not_found ||
      (ec && ec != std::errc::no_such_file_or_directory)) return fail("PS3 MOGG scratch file already exists");
  RemoveStagedFile remove_scratch{decoded};
  std::ofstream output(decoded, std::ios::binary);
  if (!Write(output, header) || !Write(output, seek_map)) return fail("cannot stage decoded PS3 MOGG");

  VorbisCounter decoder(key_table_offset ? crypto_fields.StreamKey(*key_table_offset) : kVersion11StreamKey, nonce);
  auto buffer = std::make_unique<std::array<uint8_t, 65536>>();
  size_t remaining = static_cast<size_t>(size - header_size);
  bool first = true;
  while (remaining > 0) {
    if (stop.stop_requested()) return fail("PS3 MOGG preparation cancelled");
    auto chunk = std::span(*buffer).first(std::min(remaining, buffer->size()));
    if (!Read(input, chunk)) return fail("truncated encrypted PS3 MOGG payload");
    decoder.Decode(chunk);
    if (first) {
      first = false;
      if (key_table_offset) crypto_fields.FixFirstPage(chunk);
      if (!std::equal(chunk.begin(), chunk.begin() + 4, "OggS")) {
        return fail("PS3 MOGG does not decode to Ogg Vorbis");
      }
    }
    if (!Write(output, chunk)) return fail("cannot write decoded PS3 MOGG payload");
    remaining -= chunk.size();
  }
  output.close();
  const auto final_source_time = std::filesystem::last_write_time(source, ec);
  if (!output || input.peek() != std::char_traits<char>::eof() || input.bad() || ec ||
      source_time != final_source_time) return fail("PS3 MOGG changed during preparation");
  if (stop.stop_requested()) return fail("PS3 MOGG preparation cancelled");
  return PrepareNativeSongMogg(decoded, destination, error);
}

}  // namespace rb_blitz::fs
