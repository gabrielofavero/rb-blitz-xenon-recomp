// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_audio.h"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace rb_blitz::fs {
namespace {

constexpr size_t kOggHeaderBytes = 27;
constexpr size_t kMaxOggPageBytes = kOggHeaderBytes + 255 + 255 * 255;
constexpr size_t kMaxVorbisHeaderPacketBytes = 1024 * 1024;
constexpr uint32_t kSamplesPerSeek = 20000;
constexpr uint32_t kMoggHeaderBytes = 20;
constexpr uint32_t kMoggMaxHeaderBytes = 60000;
constexpr size_t kMaxSeekEntries = (kMoggMaxHeaderBytes - kMoggHeaderBytes) / 8;
constexpr uint64_t kMaxSamples = kMaxSeekEntries * uint64_t{kSamplesPerSeek};
constexpr uint64_t kMaxOggBytes = std::numeric_limits<int32_t>::max() - kMoggMaxHeaderBytes;
constexpr uint64_t kUnknownGranule = std::numeric_limits<uint64_t>::max();

constexpr uint8_t kContinued = 1;
constexpr uint8_t kFirst = 2;
constexpr uint8_t kLast = 4;

struct SeekEntry {
  uint32_t offset = 0;
  uint32_t sample = 0;
};

uint64_t ReadLittleEndian(std::span<const uint8_t> bytes) {
  uint64_t value = 0;
  for (auto it = bytes.rbegin(); it != bytes.rend(); ++it) {
    value = (value << 8) | *it;
  }
  return value;
}

void WriteWord(std::ostream& output, uint32_t word) {
  const std::array bytes{static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8),
                         static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 24)};
  output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

bool ReadBytes(std::istream& input, std::span<uint8_t> bytes) {
  return static_cast<bool>(input.read(reinterpret_cast<char*>(bytes.data()), bytes.size()));
}

constexpr auto kOggCrcTable = [] {
  std::array<uint32_t, 256> table{};
  for (uint32_t i = 0; i < table.size(); ++i) {
    uint32_t crc = i << 24;
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc << 1) ^ ((crc & 0x80000000U) ? 0x04c11db7U : 0);
    }
    table[i] = crc;
  }
  return table;
}();

uint32_t PageChecksum(std::span<const uint8_t> page) {
  uint32_t crc = 0;
  for (size_t i = 0; i < page.size(); ++i) {
    const uint8_t byte = i >= 22 && i < 26 ? 0 : page[i];
    crc = (crc << 8) ^ kOggCrcTable[(crc >> 24) ^ byte];
  }
  return crc;
}

// Vorbis packet bits are packed least significant bit first.
uint32_t ReadBits(std::span<const uint8_t> bytes, size_t bit, size_t count) {
  uint32_t value = 0;
  for (size_t i = 0; i < count; ++i, ++bit) {
    value |= uint32_t((bytes[bit / 8] >> (bit % 8)) & 1) << i;
  }
  return value;
}

// The fixed-width mode records are the last fields before the setup framing bit.
// Use the longest matching table and check its packet lengths against the Ogg granules.
std::vector<uint32_t> ReadModeBlocks(std::span<const uint8_t> packet,
                                     const std::array<uint32_t, 2>& block_sizes) {
  constexpr size_t kModeBits = 41;
  constexpr size_t kModeCountBits = 6;
  if (packet.size() <= 7 || packet.back() == 0) return {};
  const size_t framing = (packet.size() - 1) * 8 + std::bit_width(packet.back()) - 1;
  std::vector<uint32_t> blocks;
  for (size_t count = 1; count <= 64; ++count) {
    const size_t table_bits = kModeCountBits + kModeBits * count;
    if (framing < 7 * 8 + table_bits) break;
    const size_t start = framing - table_bits;
    if (ReadBits(packet, start, kModeCountBits) != count - 1) continue;
    std::vector<uint32_t> candidate;
    for (size_t offset = start + kModeCountBits; offset < framing; offset += kModeBits) {
      if (ReadBits(packet, offset + 1, 32) != 0 || ReadBits(packet, offset + 33, 8) >= 64) break;
      candidate.push_back(block_sizes[ReadBits(packet, offset, 1)]);
    }
    if (candidate.size() == count) blocks = std::move(candidate);
  }
  return blocks;
}

bool ReadCommentField(std::span<const uint8_t>& bytes) {
  if (bytes.size() < 4) return false;
  const uint64_t length = ReadLittleEndian(bytes.first(4));
  if (length > bytes.size() - 4) return false;
  bytes = bytes.subspan(4 + static_cast<size_t>(length));
  return true;
}

bool ValidateComment(std::span<const uint8_t> bytes) {
  if (!ReadCommentField(bytes) || bytes.size() < 5) return false;
  const uint64_t comment_count = ReadLittleEndian(bytes.first(4));
  bytes = bytes.subspan(4);
  if (comment_count > (bytes.size() - 1) / 4) return false;
  for (size_t i = 0; i < comment_count; ++i) {
    if (!ReadCommentField(bytes)) return false;
  }
  return !bytes.empty() && (bytes.front() & 1);
}

class VorbisSeekMap {
 public:
  VorbisSeekMap(uint32_t max_channels, bool rb4) : max_channels_(max_channels), rb4_(rb4) {}

  const NativeSongAudioInfo& Audio() const { return audio_; }
  const std::vector<SeekEntry>& Entries() const { return entries_; }

  uint64_t FinalPageOffset() const { return final_page_offset_; }
  const std::vector<uint8_t>& FinalPage() const { return final_page_; }

  bool Read(std::istream& input, uint64_t size, std::string& error, std::stop_token stop) {
    std::array<uint8_t, kMaxOggPageBytes> storage{};
    uint64_t offset = 0;
    uint32_t serial = 0;
    uint32_t sequence = 0;
    bool continued = false;
    while (offset < size) {
      if (stop.stop_requested()) {
        error = "audio preparation cancelled";
        return false;
      }
      auto page = std::span{storage};
      if (!ReadBytes(input, page.first(kOggHeaderBytes)) ||
          !std::equal(page.begin(), page.begin() + 4, "OggS") || page[4] != 0) {
        error = "invalid Ogg page header";
        return false;
      }
      const uint8_t flags = page[5];
      const auto page_serial = static_cast<uint32_t>(ReadLittleEndian(page.subspan(14, 4)));
      if (sequence == 0) serial = page_serial;
      if ((flags & ~(kContinued | kFirst | kLast)) != 0 ||
          bool(flags & kFirst) != (sequence == 0) || bool(flags & kContinued) != continued ||
          serial != page_serial || ReadLittleEndian(page.subspan(18, 4)) != sequence) {
        error = "Ogg stream has invalid page order or multiple logical streams";
        return false;
      }

      // Some RB4 exports have an incomplete or damaged EOS page. Never
      // publish its bytes. Close the preceding verified page in staging only.
      const auto recover_tail = [&] {
        if (!rb4_ || !(flags & kLast) || continued || !audio_.samples ||
            size - offset > kMaxOggPageBytes || input.bad() ||
            offset <= final_page_offset_ || offset - final_page_offset_ > kMaxOggPageBytes) return false;
        input.clear();
        input.seekg(-static_cast<std::streamoff>(size - final_page_offset_), std::ios::end);
        final_page_.resize(offset - final_page_offset_);
        if (!ReadBytes(input, final_page_) ||
            PageChecksum(final_page_) != ReadLittleEndian(std::span(final_page_).subspan(22, 4)) ||
            ReadLittleEndian(std::span(final_page_).subspan(6, 8)) != audio_.samples) return false;
        final_page_[5] |= kLast;
        const auto checksum = PageChecksum(final_page_);
        for (int i = 0; i < 4; ++i) final_page_[22 + i] = uint8_t(checksum >> (8 * i));
        audio_.recovered_tail = true;
        AppendEntries(audio_.samples);
        return true;
      };
      const auto lacing = page.subspan(kOggHeaderBytes, page[26]);
      if (!ReadBytes(input, lacing)) {
        if (input.eof() && recover_tail()) return true;
        error = "truncated Ogg lacing table";
        return false;
      }
      size_t body_size = 0;
      for (const uint8_t segment : lacing) body_size += segment;
      const auto body = page.subspan(kOggHeaderBytes + lacing.size(), body_size);
      const size_t page_size = kOggHeaderBytes + lacing.size() + body.size();
      if (page_size > size - offset || !ReadBytes(input, body) ||
          PageChecksum(page.first(page_size)) != ReadLittleEndian(page.subspan(22, 4))) {
        if (page_size >= size - offset && !input.fail() && recover_tail()) return true;
        error = "truncated or corrupt Ogg page";
        return false;
      }

      const uint64_t granule = ReadLittleEndian(page.subspan(6, 8));
      if (!ReadPackets(lacing, body, continued, granule, offset, flags & kLast, error)) return false;
      continued = lacing.empty() ? continued : lacing.back() == 255;
      final_page_offset_ = offset;
      offset += page_size;
      ++sequence;
      if (flags & kLast) {
        if (offset != size || continued || header_count_ != 3 || granule == 0 ||
            granule != audio_.samples || input.peek() != std::char_traits<char>::eof()) {
          error = "invalid end of Vorbis stream";
          return false;
        }
        AppendEntries(audio_.samples);
        return true;
      }
    }
    error = "Vorbis stream is missing its final page";
    return false;
  }

 private:
  bool ReadHeader(std::string& error) {
    const std::span packet{header_packet_};
    constexpr std::array types{1, 3, 5};
    if (packet.size() < 7 || packet.front() != types[header_count_] ||
        !std::equal(packet.begin() + 1, packet.begin() + 7, "vorbis")) {
      error = "stream is missing a Vorbis header packet";
      return false;
    }
    if (header_count_ == 0) {
      if (packet.size() != 30 || ReadLittleEndian(packet.subspan(7, 4)) != 0 || packet[29] != 1) {
        error = "invalid Vorbis identification packet";
        return false;
      }
      audio_.channels = packet[11];
      audio_.sample_rate = static_cast<uint32_t>(ReadLittleEndian(packet.subspan(12, 4)));
      const uint8_t small_block = packet[28] & 15;
      const uint8_t large_block = packet[28] >> 4;
      if (small_block < 6 || large_block > 13 || large_block < small_block) {
        error = "invalid Vorbis block size";
        return false;
      }
      if (audio_.channels < 1 || audio_.channels > max_channels_ ||
          (audio_.sample_rate != 44100 && audio_.sample_rate != 48000 &&
           !(rb4_ && audio_.sample_rate == 36000))) {
        error = "Vorbis channel count or sample rate is unsupported";
        return false;
      }
      block_sizes_ = {1U << small_block, 1U << large_block};
    } else if (header_count_ == 1 && !ValidateComment(packet.subspan(7))) {
      error = "invalid Vorbis comment packet";
      return false;
    } else if (header_count_ == 2) {
      mode_blocks_ = ReadModeBlocks(packet, block_sizes_);
      if (mode_blocks_.empty()) {
        error = "invalid Vorbis mode table";
        return false;
      }
      mode_mask_ = (1U << std::bit_width(mode_blocks_.size() - 1)) - 1;
    }
    header_packet_.clear();
    ++header_count_;
    return true;
  }

  bool ReadPackets(std::span<const uint8_t> lacing, std::span<const uint8_t> body, bool continued,
                   uint64_t granule, uint64_t offset, bool last, std::string& error) {
    bool packet_begins_here = !continued;
    bool audio_completed = false;
    uint32_t previous_block = 0;
    uint64_t decoded_here = 0;
    uint64_t samples_on_page = 0;
    for (const uint8_t segment : lacing) {
      const auto bytes = body.first(segment);
      body = body.subspan(segment);
      if (header_count_ < 3) {
        if (header_packet_.size() + segment > kMaxVorbisHeaderPacketBytes) {
          error = "Vorbis header packet exceeds the size limit";
          return false;
        }
        header_packet_.insert(header_packet_.end(), bytes.begin(), bytes.end());
        if (segment < 255 && !ReadHeader(error)) return false;
      } else {
        if (!packet_prefix_ && !bytes.empty()) packet_prefix_ = bytes.front();
        if (segment < 255) {
          const uint32_t mode = (packet_prefix_.value_or(1) >> 1) & mode_mask_;
          if (!packet_prefix_ || (*packet_prefix_ & 1) || mode >= mode_blocks_.size()) {
            error = "invalid Vorbis audio packet type or mode";
            return false;
          }
          packet_prefix_.reset();
          audio_completed = true;
          const uint32_t block = mode_blocks_[mode];
          if (last_block_ != 0) samples_on_page += (last_block_ + block) / 4;
          last_block_ = block;
          if (packet_begins_here) {
            if (previous_block != 0) decoded_here += (previous_block + block) / 4;
            previous_block = block;
          }
        }
      }
      if (segment < 255) packet_begins_here = true;
    }
    if (!audio_completed) {
      if (granule == 0 || granule == kUnknownGranule) return true;
      error = "Vorbis page advances its granule without an audio packet";
      return false;
    }
    if (granule < audio_.samples || granule > kMaxSamples) {
      error = "invalid Vorbis sample position or duration exceeds MOGG seek map capacity";
      return false;
    }
    if (have_audio_granule_ && (granule - audio_.samples > samples_on_page ||
                               (!last && granule - audio_.samples != samples_on_page))) {
      error = "Vorbis packet lengths disagree with the Ogg sample positions";
      return false;
    }
    have_audio_granule_ = true;
    audio_.samples = granule;

    // The first whole packet primes the decoder after a raw seek. The remaining
    // packet overlaps give the decoded PCM span ending at this page's granule.
    // The EOS granule can trim the last packet and cannot supply that anchor.
    if (!last && decoded_here != 0 && decoded_here <= granule) {
      const auto first_sample = static_cast<uint32_t>(granule - decoded_here);
      if (first_sample > anchor_.sample) {
        AppendEntries(first_sample);
        anchor_ = {static_cast<uint32_t>(offset), first_sample};
      }
    }
    return true;
  }

  void AppendEntries(uint64_t until_sample) {
    while (entries_.size() * uint64_t{kSamplesPerSeek} < until_sample) entries_.push_back(anchor_);
  }

  NativeSongAudioInfo audio_;
  uint32_t max_channels_;
  bool rb4_;
  uint64_t final_page_offset_ = 0;
  std::vector<uint8_t> final_page_;
  size_t header_count_ = 0;
  std::vector<uint8_t> header_packet_;
  std::array<uint32_t, 2> block_sizes_{};
  std::vector<uint32_t> mode_blocks_;
  uint32_t mode_mask_ = 0;
  std::optional<uint8_t> packet_prefix_;
  uint32_t last_block_ = 0;
  bool have_audio_granule_ = false;
  SeekEntry anchor_;
  std::vector<SeekEntry> entries_;
};

std::optional<NativeSongAudioInfo> PrepareVorbis(const std::filesystem::path& source,
                                                 const std::filesystem::path& destination,
                                                 bool wrapped, uint32_t max_channels, uint32_t* streamed_offset, bool rb4,
                                                 std::string& error, std::stop_token stop) {
  error.clear();
  std::error_code ec;
  const auto source_time = std::filesystem::last_write_time(source, ec);
  if (ec) {
    error = "cannot inspect Vorbis source";
    return std::nullopt;
  }
  std::ifstream input(source, std::ios::binary | std::ios::ate);
  const auto file_size = static_cast<std::streamoff>(input.tellg());
  if (file_size <= 0 || static_cast<uint64_t>(file_size) > kMaxOggBytes) {
    error = "cannot open Vorbis source or file size exceeds MOGG offset capacity";
    return std::nullopt;
  }

  input.seekg(0);
  uint32_t payload_start = 0;
  if (wrapped) {
    std::array<uint8_t, kMoggHeaderBytes> header{};
    const auto bytes = std::span{header};
    if (!ReadBytes(input, bytes) || ReadLittleEndian(bytes.first(4)) != 10) {
      error = "audio requires an unencrypted version-10 MOGG";
      return std::nullopt;
    }
    const auto map_version = ReadLittleEndian(bytes.subspan(8, 4));
    // Revisions 14 through 17 have the same bounded eight-byte anchors.
    // Rebuild revision 16 from verified Ogg pages, ignoring the source anchors.
    if (map_version < 14 || map_version > 17) {
      error = "unsupported source MOGG seek map revision";
      return std::nullopt;
    }
    payload_start = static_cast<uint32_t>(ReadLittleEndian(bytes.subspan(4, 4)));
    const uint64_t entries = ReadLittleEndian(bytes.subspan(16, 4));
    if (entries == 0 || entries > kMaxSeekEntries || payload_start != kMoggHeaderBytes + 8 * entries ||
        payload_start >= file_size) {
      error = "invalid source MOGG seek map envelope";
      return std::nullopt;
    }
    input.seekg(payload_start);
  }

  VorbisSeekMap map(max_channels, rb4);
  const auto payload_size = file_size - payload_start;
  if (!map.Read(input, static_cast<uint64_t>(payload_size), error, stop)) return std::nullopt;
  input.clear();
  input.seekg(payload_start);

  if (std::filesystem::symlink_status(destination, ec).type() != std::filesystem::file_type::not_found ||
      (ec && ec != std::errc::no_such_file_or_directory)) {
    error = "MOGG staging destination already exists or cannot be inspected";
    return std::nullopt;
  }
  std::ofstream output(destination, std::ios::binary);
  if (!output) {
    error = "cannot create MOGG staging file";
    return std::nullopt;
  }

  const auto entries = static_cast<uint32_t>(map.Entries().size());
  WriteWord(output, 10);
  WriteWord(output, kMoggHeaderBytes + 8 * entries);
  WriteWord(output, 16);
  WriteWord(output, kSamplesPerSeek);
  WriteWord(output, entries);
  for (const SeekEntry& entry : map.Entries()) {
    WriteWord(output, entry.offset);
    WriteWord(output, entry.sample);
  }
  std::array<char, 65536> buffer{};
  const bool recovered = map.Audio().recovered_tail;
  auto remaining = recovered ? static_cast<std::streamoff>(map.FinalPageOffset())
                             : (streamed_offset ? 0 : payload_size);
  while (remaining > 0 && output && !stop.stop_requested()) {
    const auto count = std::min<std::streamoff>(remaining, buffer.size());
    if (!input.read(buffer.data(), count)) break;
    output.write(buffer.data(), count);
    remaining -= count;
  }
  if (recovered && remaining == 0) {
    const auto& page = map.FinalPage();
    output.write(reinterpret_cast<const char*>(page.data()), page.size());
  }
  output.close();
  const auto final_source_time = std::filesystem::last_write_time(source, ec);
  if (remaining != 0 || !output || input.bad() || stop.stop_requested() ||
      (!streamed_offset && !recovered && input.peek() != std::char_traits<char>::eof()) ||
      ec || source_time != final_source_time) {
    std::filesystem::remove(destination, ec);
    error = stop.stop_requested() ? "audio preparation cancelled"
                                 : "failed while copying Vorbis audio into the MOGG staging file";
    return std::nullopt;
  }
  if (streamed_offset) *streamed_offset = recovered ? 0 : payload_start;
  return map.Audio();
}

}  // namespace

std::optional<NativeSongAudioInfo> WrapNativeSongVorbis(const std::filesystem::path& source,
                                                       const std::filesystem::path& destination,
                                                       std::string& error, uint32_t max_channels,
                                                       std::stop_token stop) {
  return PrepareVorbis(source, destination, false, max_channels, nullptr, false, error, stop);
}

std::optional<NativeSongAudioInfo> PrepareNativeSongMogg(const std::filesystem::path& source,
                                                        const std::filesystem::path& destination,
                                                        std::string& error, std::stop_token stop,
                                                        uint32_t* streamed_offset, bool rb4) {
  return PrepareVorbis(source, destination, true, 16, streamed_offset, rb4, error, stop);
}

}  // namespace rb_blitz::fs
