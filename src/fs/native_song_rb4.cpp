// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_rb4.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string_view>

#include "assets/texture_codec.h"

namespace rb_blitz::fs {
namespace {

// Binary layouts: LibForge's songdta template, RBMidReader,
// MidiFileResourceReader and TextureReader (revision a794520f).
// https://github.com/Jacxpearce/LibForge/tree/a794520f4ff42ba51cdb8c184b250ea841b21290
class Reader {
 public:
  explicit Reader(std::span<const uint8_t> bytes) : bytes_(bytes) {}
  std::span<const uint8_t> Take(size_t count) {
    if (count > bytes_.size() - position_) throw std::runtime_error("truncated RB4 asset");
    const auto result = bytes_.subspan(position_, count);
    position_ += count;
    return result;
  }
  void Skip(size_t count) { Take(count); }
  uint8_t U8() { return Take(1)[0]; }
  uint16_t U16() { const auto b = Take(2); return b[0] | uint16_t(b[1]) << 8; }
  uint32_t U32() {
    const auto b = Take(4);
    return b[0] | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
  }
  float Float() { return std::bit_cast<float>(U32()); }
  uint32_t Count(uint32_t limit = 1000000) {
    const auto count = U32();
    if (count > limit || count > budget_) throw std::runtime_error("RB4 array exceeds limits");
    budget_ -= count;
    return count;
  }
  template <typename F> uint32_t Array(F read, uint32_t limit = 1000000) {
    const auto count = Count(limit);
    for (uint32_t i = 0; i < count; ++i) read();
    return count;
  }
  void FixedArray(size_t stride) { Skip(size_t(Count()) * stride); }
  std::string String() {
    auto data = Take(Count(65536));
    // Some exports include the C terminator in the length of a lyric.
    if (!data.empty() && data.back() == 0) data = data.first(data.size() - 1);
    if (std::ranges::find(data, 0) != data.end()) throw std::runtime_error("NUL in RB4 string");
    return {reinterpret_cast<const char*>(data.data()), data.size()};
  }
  std::string FixedString(size_t count) {
    const auto data = Take(count);
    const auto end = std::ranges::find(data, 0);
    if (end == data.end()) throw std::runtime_error("unterminated RB4 metadata string");
    return {reinterpret_cast<const char*>(data.data()), static_cast<size_t>(end - data.begin())};
  }
  void Expect(uint32_t expected) {
    if (U32() != expected) throw std::runtime_error("unsupported RB4 asset layout");
  }
  bool Done() const { return position_ == bytes_.size(); }

 private:
  std::span<const uint8_t> bytes_;
  size_t position_ = 0;
  uint32_t budget_ = 2000000;
};

void SkipCompiledChart(Reader& r) {
  // Skip the compiled gameplay tables structurally; the trailing MIDI resource
  // preserves authored notes, tempos, lyrics and marker tracks losslessly.
  r.Expect(0x10);
  const auto tick_text = [&] { r.Skip(4); r.String(); };
  const auto tracks = r.Array([&] { r.String(); r.Array(tick_text); r.Skip(9); }, 10);
  r.Array([&] { r.FixedArray(8); r.FixedArray(9); }, tracks);
  r.Array([&] { r.String(); r.Skip(8); r.FixedArray(22); r.Skip(4); }, tracks);
  r.Array([&] { r.FixedArray(8); r.Skip(8); }, tracks);
  r.Array([&] { r.Array([&] { r.FixedArray(12); }, 4); }, tracks);
  r.Array([&] { r.Array([&] { r.FixedArray(16); }, 4); }, tracks);
  r.Array([&] { r.Array([&] { r.Array(tick_text); }, 4); }, tracks);
  r.Array([&] { r.Array([&] { r.Skip(4); r.FixedArray(22); }, 4); r.Skip(4); }, tracks);
  r.Array([&] { r.Array([&] { r.Array([&] { r.FixedArray(8); }); }, 4); }, tracks);
  r.Array([&] {
    r.FixedArray(53); r.FixedArray(53);  // vocal phrase markers
    r.Array([&] { r.Skip(26); r.String(); r.Skip(9); });
    r.FixedArray(4); r.FixedArray(8);
  }, 4);
  r.Expect(1); r.Expect(0xffffffff); r.Expect(std::bit_cast<uint32_t>(100.0f));
  r.FixedArray(8); r.FixedArray(16); r.Skip(4);
  r.Expect(tracks); r.Skip(4);
  if (r.U8() != 0) throw std::runtime_error("invalid RB4 chart marker");
  r.Skip(8);
  r.Array([&] { r.FixedArray(8); }, tracks);
  r.Array([&] { r.FixedArray(13); }, tracks);
  r.Array([&] { r.FixedArray(8); }, tracks);
  r.FixedArray(12); r.FixedArray(8);
  r.Array([&] { r.Skip(8); r.FixedArray(4); });
  r.FixedArray(12); r.FixedArray(12); r.FixedArray(8);
}

void Big(std::vector<uint8_t>& out, uint32_t value, size_t count) {
  for (size_t i = count; i != 0; --i) out.push_back(static_cast<uint8_t>(value >> ((i - 1) * 8)));
}

void Variable(std::vector<uint8_t>& out, uint32_t value) {
  if (value > 0x0fffffff) throw std::runtime_error("RB4 MIDI delta exceeds SMF limits");
  uint8_t bytes[4];
  size_t count = 0;
  bytes[count++] = value & 127;
  while ((value >>= 7) != 0) bytes[count++] = (value & 127) | 128;
  while (count) out.push_back(bytes[--count]);
}

std::vector<uint8_t> ReadMidiResource(Reader& r) {
  r.Expect(2); r.Skip(4);
  std::vector<std::vector<uint8_t>> tracks;
  size_t output_bytes = 14;
  constexpr size_t output_limit = 32 * 1024 * 1024;
  r.Array([&] {
    r.Skip(5);
    const auto count = r.Count();
    const auto events = r.Take(size_t(count) * 8);
    std::vector<std::string> strings;
    r.Array([&] { strings.push_back(r.String()); }, 65536);
    std::vector<uint8_t> track;
    Reader e(events);
    uint32_t previous = 0;
    for (uint32_t i = 0; i < count; ++i) {
      if (track.size() > output_limit - output_bytes - 32) {
        throw std::runtime_error("expanded RB4 MIDI exceeds size limit");
      }
      const auto tick = e.U32();
      if (tick < previous) throw std::runtime_error("unordered RB4 MIDI events");
      Variable(track, tick - previous);
      previous = tick;
      const auto kind = e.U8(), a = e.U8(), b = e.U8(), c = e.U8();
      if (kind == 1) {
        const auto type = a >> 4;
        // Some harmony charts use 0xff for unspecified note-off velocity.
        const uint8_t velocity = type == 8 && c == 0xff ? 0 : c;
        if (type < 8 || type > 14 || b > 127 || velocity > 127) {
          throw std::runtime_error("invalid RB4 MIDI channel event");
        }
        track.insert(track.end(), {a, b});
        if (type != 12 && type != 13) track.push_back(velocity);
      } else if (kind == 2) {
        if ((a | b | c) == 0) throw std::runtime_error("zero RB4 MIDI tempo");
        track.insert(track.end(), {0xff, 0x51, 3, a, c, b});
      } else if (kind == 4) {
        if (a == 0 || b == 0 || (b & (b - 1)) != 0 || b > 128) {
          throw std::runtime_error("invalid RB4 MIDI time signature");
        }
        uint8_t power = 0;
        for (auto denominator = b; denominator > 1; denominator >>= 1) ++power;
        track.insert(track.end(), {0xff, 0x58, 4, a, power, 24, 8});
      } else if (kind == 8) {
        const auto index = b | uint16_t(c) << 8;
        if ((a != 1 && a != 2 && a != 3 && a != 5) || index >= strings.size()) {
          throw std::runtime_error("invalid RB4 MIDI string reference");
        }
        track.insert(track.end(), {0xff, a});
        if (strings[index].size() > output_limit - output_bytes - track.size() - 16) {
          throw std::runtime_error("expanded RB4 MIDI text exceeds size limit");
        }
        Variable(track, static_cast<uint32_t>(strings[index].size()));
        track.insert(track.end(), strings[index].begin(), strings[index].end());
      } else {
        throw std::runtime_error("unsupported RB4 MIDI event");
      }
    }
    track.insert(track.end(), {0, 0xff, 0x2f, 0});
    output_bytes += 8 + track.size();
    if (output_bytes > output_limit - 32) throw std::runtime_error("expanded RB4 MIDI exceeds size limit");
    tracks.push_back(std::move(track));
  }, 64);
  if (tracks.empty()) throw std::runtime_error("empty RB4 MIDI resource");
  const auto final_tick = r.U32();
  if (final_tick == 0x56455223) throw std::runtime_error("Fuser MIDI is unsupported");
  r.Skip(28); r.Expect(final_tick - 1); r.Skip(16);
  r.FixedArray(12); r.FixedArray(12); r.FixedArray(8); r.Expect(0);
  const auto names = r.Array([&] { r.String(); }, 64);
  if (names != tracks.size() || !r.Done()) throw std::runtime_error("invalid RB4 MIDI resource tail");
  std::vector<uint8_t> midi{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1};
  Big(midi, static_cast<uint32_t>(tracks.size()), 2);
  Big(midi, 480, 2);
  for (const auto& track : tracks) {
    midi.insert(midi.end(), {'M', 'T', 'r', 'k'});
    Big(midi, static_cast<uint32_t>(track.size()), 4);
    midi.insert(midi.end(), track.begin(), track.end());
  }
  return midi;
}

uint32_t Milliseconds(float value) {
  if (!std::isfinite(value) || value < 0 || value > 24 * 60 * 60 * 1000) return 0;
  return static_cast<uint32_t>(value);
}

}  // namespace

std::optional<NativeRb4Metadata> ReadNativeRb4Metadata(std::span<const uint8_t> bytes,
                                                      std::string& error) {
  error.clear();
  try {
    if (bytes.size() != 1202) throw std::runtime_error("unsupported RB4 song metadata size");
    Reader r(bytes);
    r.Expect(11); r.Skip(24);
    NativeRb4Metadata result;
    result.preview_start_ms = Milliseconds(r.Float());
    result.preview_end_ms = Milliseconds(r.Float());
    // Float-authored thirty-second previews can span 30001 integer milliseconds.
    // Keep the authored start when fitting the existing guest preview window.
    if (result.preview_end_ms > result.preview_start_ms) {
      result.preview_end_ms = std::min(result.preview_end_ms, result.preview_start_ms + 30000);
    }
    result.title = r.FixedString(256); result.artist = r.FixedString(256);
    result.album = r.FixedString(256);
    r.Skip(4); result.year = r.U32(); r.Skip(4 + 64 + 4);
    if (result.year < 1000 || result.year > 9999) result.year = 0;
    for (auto& rank : result.ranks) {
      const auto value = r.Float();
      rank = std::isfinite(value) && value > 0 && value <= 1000 ? static_cast<unsigned>(value) : 0;
    }
    if (result.title.empty() || result.artist.empty()) throw std::runtime_error("empty RB4 title or artist");
    return result;
  } catch (const std::runtime_error& failure) { error = failure.what(); return {}; }
}

std::optional<std::vector<uint8_t>> ReadNativeRb4Midi(std::span<const uint8_t> bytes,
                                                     std::string& error) {
  error.clear();
  try {
    if (bytes.size() > 32 * 1024 * 1024) throw std::runtime_error("RB4 chart exceeds size limit");
    Reader r(bytes);
    SkipCompiledChart(r);
    return ReadMidiResource(r);
  } catch (const std::runtime_error& failure) { error = failure.what(); return {}; }
}

std::optional<std::string> ReadNativeRb4Artwork(std::span<const uint8_t> bytes,
                                               std::string& error) {
  error.clear();
  try {
    if (bytes.size() > 2 * 1024 * 1024) throw std::runtime_error("RB4 artwork exceeds size limit");
    Reader r(bytes);
    r.Expect(6);
    const auto version = r.U32();
    if (version != 9 && version != 12) throw std::runtime_error("unsupported RB4 texture version");
    r.Skip(version == 12 ? 0x7c : 0xac);
    const auto levels = r.Count(12);
    uint32_t width = 0, height = 0;
    for (uint32_t i = 0; i < levels; ++i) {
      const auto w = r.U32(), h = r.U32(); r.Skip(version == 12 ? 12 : 4);
      if (i == 0) { width = w; height = h; }
      if (w == 0 || h == 0 || w > 512 || h > 512 ||
          w != std::max(1u, width >> i) || h != std::max(1u, height >> i)) {
        throw std::runtime_error("invalid RB4 texture mip dimensions");
      }
    }
    r.Skip(4);
    const auto size = r.U32();
    const auto data = r.Take(size);
    if (levels == 0 || width % 4 || height % 4 || size != size_t(width) * height / 2) {
      throw std::runtime_error("unsupported RB4 artwork compression");
    }
    for (uint32_t i = 1; i < levels; ++i) {
      const auto mip_size = r.U32();
      const auto expected = assets::MipLevelBytes(assets::TextureFormat::kDxt1, width, height, i);
      if (mip_size != expected) throw std::runtime_error("invalid RB4 artwork mip size");
      r.Skip(mip_size);
    }
    r.Skip(28);
    if (!r.Done()) throw std::runtime_error("invalid RB4 artwork tail");
    std::vector<uint8_t> rgba(size_t(width) * height * 4);
    assets::DecodeDxt1(data.data(), width, height, rgba.data());
    return assets::BuildPlatformTexture(rgba.data(), width, height, assets::TextureFormat::kDxt1, 0, false);
  } catch (const std::runtime_error& failure) { error = failure.what(); return {}; }
}

}  // namespace rb_blitz::fs
