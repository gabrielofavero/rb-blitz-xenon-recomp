// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_edat.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <ranges>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

extern "C" {
#include <excrypt_md5.h>
#include <rijndael.h>
}

namespace rb_blitz::fs {
namespace {

using Block = std::array<uint8_t, 16>;
using Bytes = std::span<const uint8_t>;
using MutableBytes = std::span<uint8_t>;
constexpr size_t kMaxChartBytes = 8 * 1024 * 1024;
constexpr size_t kMaxEdatBytes = kMaxChartBytes + 512 * 1024;
constexpr size_t kHeaderBytes = 0x100;
constexpr uint32_t kLocalLicense = 2;
constexpr uint32_t kFreeLicense = 3;
constexpr uint32_t kCompressed = 1;
constexpr uint32_t kWrappedKey = 8;
constexpr uint32_t kKnownFlags = 0x0d;
constexpr Block kEdatWrappingKey{0xbe, 0x95, 0x9c, 0xa8, 0x30, 0x8d, 0xef, 0xa2,
                                 0xe5, 0xe1, 0x80, 0xc6, 0x37, 0x12, 0xa9, 0xae};
constexpr Block kDeveloperHashKey{0x6b, 0xa5, 0x29, 0x76, 0xef, 0xda, 0x16, 0xef,
                                 0x3c, 0x33, 0x9f, 0xb2, 0x97, 0x1e, 0x25, 0x6b};
constexpr Block kTitleHashKey{0x9b, 0x51, 0x5f, 0xea, 0xcf, 0x75, 0x06, 0x49,
                              0x81, 0xaa, 0x60, 0x4d, 0x91, 0xa5, 0x4e, 0x97};
constexpr Block kRapWrappingKey{0x86, 0x9f, 0x77, 0x45, 0xc1, 0x3f, 0xd8, 0x90,
                                 0xcc, 0xf2, 0x91, 0x88, 0xe3, 0xcc, 0x3e, 0xdf};
constexpr Block kRapXor{0xa9, 0x3e, 0x1f, 0xd6, 0x7c, 0x55, 0xa3, 0x29,
                        0xb7, 0x5f, 0xdd, 0xa6, 0x2a, 0x95, 0xc7, 0xa5};
constexpr Block kRapSubtract{0x67, 0xd4, 0x5d, 0xa3, 0x29, 0x6d, 0x00, 0x6a,
                             0x4e, 0x7c, 0x53, 0x7b, 0xf5, 0x53, 0x8c, 0x74};
constexpr Block kRapOrder{12, 3, 6, 4, 1, 11, 15, 8, 2, 7, 0, 5, 10, 14, 13, 9};

uint64_t BigEndian(Bytes bytes) {
  uint64_t value = 0;
  for (auto byte : bytes) value = (value << 8) | byte;
  return value;
}

bool Magic(Bytes bytes, std::string_view expected) {
  return bytes.size() >= expected.size() && std::equal(expected.begin(), expected.end(), bytes.begin());
}

bool SafeIdentifier(std::string_view text) {
  return !text.empty() && text.size() <= 48 && std::ranges::all_of(text, [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

struct EdatHeader {
  std::string_view content_id;
  uint32_t license = 0;
  uint32_t flags = 0;
  size_t block_size = 0;
  size_t midi_size = 0;
};

std::optional<EdatHeader> ReadHeader(Bytes bytes) {
  if (bytes.size() < kNativePs3EdatHeaderSize || !Magic(bytes, std::string_view("NPD\0", 4)) ||
      BigEndian(bytes.subspan(4, 4)) != 2 || BigEndian(bytes.subspan(12, 4)) != 0) return {};
  const auto license = static_cast<uint32_t>(BigEndian(bytes.subspan(8, 4)));
  const auto flags = static_cast<uint32_t>(BigEndian(bytes.subspan(0x80, 4)));
  const auto block_size = BigEndian(bytes.subspan(0x84, 4));
  const auto midi_size = BigEndian(bytes.subspan(0x88, 8));
  const auto id_field = bytes.subspan(0x10, 48);
  const auto nul = std::ranges::find(id_field, 0);
  const std::string_view id(reinterpret_cast<const char*>(id_field.data()), nul - id_field.begin());
  if (!SafeIdentifier(id) || id.size() < 21 || id[6] != '-' || id.substr(16, 4) != "_00-" ||
      !std::all_of(nul, id_field.end(), [](uint8_t value) { return value == 0; })) return {};
  const auto title_id = id.substr(7, 9);
  if (title_id != "BLUS30050" && title_id != "BLES00228" &&
      title_id != "BLUS30463" && title_id != "BLES00986") return {};
  if ((license != kLocalLicense && license != kFreeLicense) || (flags & ~kKnownFlags) ||
      block_size < 1024 || block_size > 32768 || (block_size & (block_size - 1)) ||
      midi_size < 14 || midi_size > kMaxChartBytes) return {};
  return EdatHeader{id, license, flags, static_cast<size_t>(block_size), static_cast<size_t>(midi_size)};
}

bool ReadBytes(std::ifstream& input, MutableBytes bytes) {
  return bool(input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
}

Block ReadBlock(Bytes bytes) {
  Block block{};
  std::copy_n(bytes.begin(), block.size(), block.begin());
  return block;
}

Block Xor(Block left, const Block& right) {
  for (size_t i = 0; i < left.size(); ++i) left[i] ^= right[i];
  return left;
}

class AesEncrypt {
 public:
  explicit AesEncrypt(const Block& key) : rounds_(rijndaelSetupEncrypt(schedule_.data(), key.data(), 128)) {}

  Block Encrypt(const Block& input) const {
    Block output{};
    rijndaelEncrypt(schedule_.data(), rounds_, input.data(), output.data());
    return output;
  }

 private:
  std::array<uint32_t, RKLENGTH(128)> schedule_{};
  int rounds_;
};

void DecryptCbc(const Block& key, Block iv, Bytes encrypted, MutableBytes output) {
  std::array<uint32_t, RKLENGTH(128)> schedule{};
  // ReXGlue's excrypt converts an existing forward schedule in place.
  rijndaelSetupEncrypt(schedule.data(), key.data(), 128);
  const int rounds = rijndaelSetupDecrypt(schedule.data(), key.data(), 128);
  for (size_t offset = 0; offset < encrypted.size(); offset += iv.size()) {
    const auto block = ReadBlock(encrypted.subspan(offset));
    Block decoded{};
    rijndaelDecrypt(schedule.data(), rounds, block.data(), decoded.data());
    decoded = Xor(decoded, iv);
    std::copy(decoded.begin(), decoded.end(), output.begin() + offset);
    iv = block;
  }
}

Block DecryptKey(const Block& wrapping_key, const Block& wrapped) {
  Block result{};
  DecryptCbc(wrapping_key, {}, wrapped, result);
  return result;
}

Block ShiftCmacKey(Block input) {
  const bool carry_polynomial = (input.front() & 0x80) != 0;
  unsigned carry = 0;
  for (auto& byte : input | std::views::reverse) {
    const unsigned shifted = (static_cast<unsigned>(byte) << 1) | carry;
    byte = static_cast<uint8_t>(shifted);
    carry = shifted >> 8;
  }
  if (carry_polynomial) input.back() ^= 0x87;
  return input;
}

// AES-CMAC per RFC 4493. EDAT authenticates the encoded bytes before decoding.
Block Cmac(const Block& key, Bytes message) {
  const AesEncrypt aes(key);
  auto tail_key = ShiftCmacKey(aes.Encrypt({}));
  Block chain{};
  while (message.size() > 16) {
    chain = aes.Encrypt(Xor(chain, ReadBlock(message)));
    message = message.subspan(16);
  }
  Block tail{};
  std::ranges::copy(message, tail.begin());
  if (message.size() < 16) {
    tail[message.size()] = 0x80;
    tail_key = ShiftCmacKey(tail_key);
  }
  return aes.Encrypt(Xor(Xor(chain, tail), tail_key));
}

bool TitleMatches(Bytes header, const std::filesystem::path& path) {
  const auto name = path.filename().u8string();
  std::vector<uint8_t> data;
  const auto id = header.subspan(0x10, 48);
  data.insert(data.end(), id.begin(), id.end());
  data.insert(data.end(), name.begin(), name.end());
  const auto expected = ReadBlock(header.subspan(0x50));
  if (Cmac(kTitleHashKey, data) == expected) return true;

  // Official tools and custom packagers differ in the case of the EDAT suffix.
  const auto extension = name.find_last_of('.');
  if (extension == decltype(name)::npos) return false;
  auto suffix = MutableBytes(data).subspan(id.size() + extension + 1);
  for (auto& byte : suffix) if (byte >= 'a' && byte <= 'z') byte -= 'a' - 'A';
  if (Cmac(kTitleHashKey, data) == expected) return true;
  for (auto& byte : suffix) if (byte >= 'A' && byte <= 'Z') byte += 'a' - 'A';
  return Cmac(kTitleHashKey, data) == expected;
}

std::optional<Block> ReadRap(const std::filesystem::path& path) {
  std::error_code ec;
  if (path.empty() || !std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) || ec) return {};
#ifdef _WIN32
  const auto attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
#endif
  std::ifstream input(path, std::ios::binary);
  Block rap{};
  if (!ReadBytes(input, rap) || input.peek() != std::char_traits<char>::eof() || input.bad()) return {};
  auto key = DecryptKey(kRapWrappingKey, rap);
  for (int round = 0; round < 5; ++round) {
    key = Xor(key, kRapXor);
    for (size_t i = kRapOrder.size() - 1; i > 0; --i) key[kRapOrder[i]] ^= key[kRapOrder[i - 1]];
    int borrow = 0;
    for (const size_t index : kRapOrder) {
      const int difference = key[index] - kRapSubtract[index] - borrow;
      key[index] = static_cast<uint8_t>(difference);
      borrow = difference < 0;
    }
  }
  return key;
}

Block RockBandKey(std::string_view group) {
  constexpr std::string_view prefix = "Ih38rtW1ng3r";
  constexpr std::string_view suffix = "10025250";
  Block key{};
  ExCryptMd5(reinterpret_cast<const uint8_t*>(prefix.data()), static_cast<uint32_t>(prefix.size()),
             reinterpret_cast<const uint8_t*>(group.data()), static_cast<uint32_t>(group.size()),
             reinterpret_cast<const uint8_t*>(suffix.data()), static_cast<uint32_t>(suffix.size()),
             key.data(), static_cast<uint32_t>(key.size()));
  return key;
}

struct CompressedBlock {
  uint64_t offset;
  uint64_t length;
  bool compressed;
};

CompressedBlock ReadCompressedBlock(Bytes record) {
  // The four BE fields are individually masked by pairs of words in the CMAC.
  Block fields{};
  constexpr std::array<std::pair<size_t, size_t>, 4> mask_words{{{12, 8}, {4, 8}, {12, 0}, {4, 0}}};
  for (size_t word = 0; word < mask_words.size(); ++word) {
    const auto [first, second] = mask_words[word];
    for (size_t byte = 0; byte < 4; ++byte) {
      const auto i = word * 4 + byte;
      fields[i] = record[16 + i] ^ record[first + byte] ^ record[second + byte];
    }
  }
  const Bytes bytes(fields);
  return {BigEndian(bytes.first(8)), BigEndian(bytes.subspan(8, 4)), BigEndian(bytes.last(4)) != 0};
}

// The EDAT block codec uses an adaptive binary range coder and LZ backreferences.
// The probability contexts are separate for literals, lengths and distances.
class EdatRangeDecoder {
 public:
  explicit EdatRangeDecoder(Bytes input) : input_(input.subspan(5)),
      code_(static_cast<uint32_t>(BigEndian(input.subspan(1, 4)))) {
    std::fill_n(probability_.begin(), 0xca8, 0x80);
  }

  unsigned Bit(size_t context) {
    if (context >= probability_.size()) {
      valid_ = false;
      return 0;
    }
    Normalize();
    auto& probability = probability_[context];
    const uint32_t split = (range_ >> 8) * probability;
    probability -= probability >> 3;
    if (code_ < split) {
      range_ = split;
      probability += 31;
      return 1;
    }
    code_ -= split;
    range_ -= split;
    return 0;
  }

  // Short magnitudes are entirely modeled. Larger ones use direct middle bits.
  unsigned Magnitude(size_t context, unsigned width, size_t modeled_stride, size_t high_bit) {
    unsigned result = 1;
    for (unsigned bit = 3; bit <= std::min(width, 4u); ++bit) {
      result = 2 * result + Bit(context + high_bit);
    }
    if (width >= 5) {
      Normalize();
      for (unsigned bit = 5; bit <= width; ++bit) {
        range_ >>= 1;
        const bool below_midpoint = code_ < range_;
        if (!below_midpoint) code_ -= range_;
        result = 2 * result + below_midpoint;
      }
    }
    for (unsigned bit = 0; bit <= std::min(width, 2u); ++bit) {
      result = 2 * result + Bit(context + bit * modeled_stride);
    }
    return result;
  }

  bool valid() const { return valid_; }

 private:
  void Normalize() {
    if (range_ >= (1u << 24)) return;
    if (input_.empty()) {
      valid_ = false;
      return;
    }
    range_ <<= 8;
    code_ = (code_ << 8) | input_.front();
    input_ = input_.subspan(1);
  }

  Bytes input_;
  std::array<uint8_t, 0xcc8> probability_{};
  uint32_t code_;
  uint32_t range_ = UINT32_MAX;
  bool valid_ = true;
};

bool InflateEdat(Bytes input, MutableBytes output) {
  if (input.size() < 5) return false;
  const unsigned literal_shift = input.front();
  if (literal_shift > 0x80) {
    const uint64_t raw_size = BigEndian(input.subspan(1, 4));
    if (raw_size != output.size() || raw_size > input.size() - 5) return false;
    std::ranges::copy(input.subspan(5, output.size()), output.begin());
    return true;
  }
  if (literal_shift > 11) return false;

  EdatRangeDecoder decoder(input);
  size_t written = 0;
  size_t state = 0;
  uint8_t previous_byte = 0;
  while (written < output.size() && decoder.valid()) {
    if (decoder.Bit(0xb68 + state) == 0) {
      if (state > 0) --state;
      const unsigned history = static_cast<unsigned>(((written & 7) << 8) | previous_byte);
      const unsigned context = ((history >> literal_shift) & 7) * 255;
      unsigned symbol = 1;
      while (symbol < 256) symbol = 2 * symbol + decoder.Bit(context + symbol - 1);
      previous_byte = static_cast<uint8_t>(symbol);
      output[written++] = previous_byte;
      continue;
    }

    // A prefix of ones selects the length magnitude. A zero first bit selects length two.
    int width = -1;
    while (width < 6 && decoder.Bit(0xb68 + state + 8 * (width + 2))) ++width;
    unsigned length_symbol = 1;
    if (width >= 0) {
      const size_t history = ((written << width) & 3) * 8 + (state & 7);
      length_symbol = decoder.Magnitude(0xba8 + static_cast<size_t>(width) * 32 + history,
                                       static_cast<unsigned>(width), 8, 24);
      if (length_symbol == 0xff) return false;
    }
    const size_t length = length_symbol + 1;

    const int distance_base = (length <= 3) ? 0x40 : 0x160;
    const int distance_context = 0x7f1 + width + ((length <= 3) ? 0xf8 : 0);
    int distance_model;
    unsigned tree_bit;
    int tree = 1;
    do {
      distance_model = tree * 16 - distance_base;
      tree_bit = decoder.Bit(static_cast<size_t>(distance_context + tree * 8));
      tree = 2 * tree + static_cast<int>(tree_bit);
    } while (distance_model < 0);

    size_t distance = 1;
    if (distance_model > 0 || tree_bit != 0) {
      if (tree_bit == 0) distance_model -= 8;
      if (distance_model < 0 || distance_model / 8 >= 15) return false;
      distance = decoder.Magnitude(0x928 + static_cast<size_t>(distance_model),
                                   static_cast<unsigned>(distance_model / 8), 1, 4);
    }
    if (!decoder.valid() || distance > written || length > output.size() - written) return false;
    for (size_t copied = 0; copied < length; ++copied, ++written) {
      output[written] = output[written - distance];
    }
    previous_byte = output[written - 1];
    state = 6 + ((written + 1) & 1);
  }
  return decoder.valid() && written == output.size();
}

}  // namespace

std::filesystem::path NativePs3MidiRapPath(Bytes header, const std::filesystem::path& rap_directory) {
  const auto format = ReadHeader(header);
  if (rap_directory.empty() || !format || format->license != kLocalLicense) return {};
  return rap_directory / (std::string(format->content_id) + ".rap");
}

std::filesystem::path NativePs3MidiRapPath(const std::filesystem::path& midi,
                                          const std::filesystem::path& rap_directory) {
  std::ifstream input(midi, std::ios::binary);
  std::array<uint8_t, kNativePs3EdatHeaderSize> header{};
  return ReadBytes(input, header) ? NativePs3MidiRapPath(header, rap_directory) : std::filesystem::path{};
}

std::optional<std::vector<uint8_t>> ReadNativePs3Midi(const std::filesystem::path& midi,
                                                      std::string_view group,
                                                      const std::filesystem::path& rap_directory,
                                                      std::string& error,
                                                      std::span<const std::filesystem::path> fallback_raps) {
  error.clear();
  const auto fail = [&error](std::string_view reason) -> std::optional<std::vector<uint8_t>> {
    error = reason;
    return {};
  };
  std::ifstream input(midi, std::ios::binary | std::ios::ate);
  const auto size = static_cast<std::streamoff>(input.tellg());
  if (size < 14 || size > static_cast<std::streamoff>(kMaxEdatBytes)) {
    return fail("missing, truncated or oversized PS3 MIDI");
  }
  std::vector<uint8_t> data(static_cast<size_t>(size));
  input.seekg(0);
  if (!ReadBytes(input, data)) return fail("cannot read PS3 MIDI");
  const Bytes bytes(data);
  if (size <= static_cast<std::streamoff>(kMaxChartBytes) && Magic(bytes, "MThd")) return data;

  const auto format = ReadHeader(bytes);
  if (data.size() < kHeaderBytes || !format) return fail("unsupported or truncated PS3 MIDI EDAT");
  if (!TitleMatches(bytes, midi)) return fail("PS3 MIDI EDAT filename does not match its authenticated title");

  const auto unwrap = [&format](const Block& key) {
    return (format->flags & kWrappedKey) ? DecryptKey(kEdatWrappingKey, key) : key;
  };
  const auto authenticates = [&](const Block& key) {
    return Cmac(unwrap(key), bytes.first(0xa0)) == ReadBlock(bytes.subspan(0xa0));
  };

  Block content_key{};
  if (format->license == kLocalLicense) {
    bool found_rap = false;
    const auto verified_rap = [&](const std::filesystem::path& path) -> std::optional<Block> {
      const auto key = ReadRap(path);
      if (!key) return {};
      found_rap = true;
      return authenticates(*key) ? key : std::nullopt;
    };
    const auto content_rap = NativePs3MidiRapPath(bytes, rap_directory);
    auto key = verified_rap(content_rap);
    for (const auto& rap : fallback_raps) {
      if (key) break;
      if (rap != content_rap) key = verified_rap(rap);
    }
    if (!key) return fail(found_rap ? "PS3 MIDI EDAT header authentication failed" :
                                    "PS3 MIDI EDAT requires a matching 16-byte local RAP");
    content_key = *key;
  } else {
    if (!SafeIdentifier(group)) return fail("PS3 MIDI EDAT requires its original USRDIR group name");
    content_key = RockBandKey(group);
    if (Cmac(Xor(content_key, kDeveloperHashKey), bytes.first(0x60)) != ReadBlock(bytes.subspan(0x60))) {
      return fail("PS3 MIDI EDAT does not authenticate with the USRDIR group");
    }
    if (!authenticates(content_key)) return fail("PS3 MIDI EDAT header authentication failed");
  }

  const auto auth_key = unwrap(content_key);

  const size_t count = (format->midi_size + format->block_size - 1) / format->block_size;
  const size_t record_size = (format->flags & kCompressed) ? 32 : 16;
  const size_t data_start = kHeaderBytes + record_size * count;
  if (data_start > bytes.size()) return fail("truncated PS3 MIDI EDAT block table");
  const auto table = bytes.subspan(kHeaderBytes, record_size * count);
  if (Cmac(auth_key, table) != ReadBlock(bytes.subspan(0x90))) {
    return fail("PS3 MIDI EDAT block table authentication failed");
  }

  std::vector<uint8_t> midi_bytes(format->midi_size);
  std::vector<uint8_t> scratch(format->block_size);
  const auto iv = ReadBlock(bytes.subspan(0x40));
  const AesEncrypt block_key(content_key);
  size_t previous_end = data_start;
  for (size_t i = 0; i < count; ++i) {
    const size_t midi_offset = i * format->block_size;
    const size_t midi_size = std::min(format->block_size, format->midi_size - midi_offset);
    const auto record = table.subspan(i * record_size, record_size);
    const auto block = record_size == 32 ? ReadCompressedBlock(record) :
        CompressedBlock{previous_end, midi_size, false};
    if (block.offset < previous_end || block.offset > bytes.size() || block.length == 0 ||
        block.length > format->block_size || (!block.compressed && block.length != midi_size)) {
      return fail("invalid PS3 MIDI EDAT block bounds");
    }
    const auto padded = static_cast<size_t>((block.length + 15) & ~uint64_t(15));
    if (padded > bytes.size() - block.offset) return fail("truncated PS3 MIDI EDAT block");
    previous_end = static_cast<size_t>(block.offset) + padded;
    const auto encrypted = bytes.subspan(static_cast<size_t>(block.offset), padded);
    auto seed = ReadBlock(bytes.subspan(0x60));
    for (size_t byte = 0; byte < 4; ++byte) seed[15 - byte] = static_cast<uint8_t>(i >> (byte * 8));
    const auto key = unwrap(block_key.Encrypt(seed));
    if (Cmac(key, encrypted) != ReadBlock(record)) return fail("PS3 MIDI EDAT block authentication failed");
    DecryptCbc(key, iv, encrypted, scratch);
    const auto decoded = Bytes(scratch).first(static_cast<size_t>(block.length));
    auto output = MutableBytes(midi_bytes).subspan(midi_offset, midi_size);
    if (block.compressed) {
      if (!InflateEdat(decoded, output)) return fail("invalid PS3 MIDI EDAT compressed block");
    } else {
      std::ranges::copy(decoded, output.begin());
    }
  }
  return Magic(midi_bytes, "MThd") ? std::optional(std::move(midi_bytes)) :
                                    fail("PS3 MIDI EDAT does not contain a Standard MIDI File");
}

}  // namespace rb_blitz::fs
