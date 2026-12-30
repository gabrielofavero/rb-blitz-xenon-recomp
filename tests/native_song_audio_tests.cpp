// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/native_song_audio.h"

#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numbers>
#include <span>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace rb_blitz::test;
using rb_blitz::fs::NativeSongAudioRole;
using rb_blitz::fs::NativeSongAudioSource;
using rb_blitz::fs::PrepareNativeSongAudio;
using rb_blitz::fs::WrapNativeSongVorbis;
using Bytes = std::vector<uint8_t>;

void StoreWord(Bytes& bytes, size_t offset, uint32_t value) {
  for (size_t i = 0; i < 4; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}

uint32_t WordAt(const Bytes& bytes, size_t offset) {
  uint32_t value = 0;
  for (size_t i = 0; i < 4; ++i) value |= uint32_t{bytes.at(offset + i)} << (8 * i);
  return value;
}

void Page(Bytes& stream, uint32_t sequence, uint8_t flags, uint32_t granule,
          std::span<const uint8_t> lacing, std::span<const uint8_t> body) {
  Bytes page(27, 0);
  std::copy_n("OggS", 4, page.begin());
  page[5] = flags;
  StoreWord(page, 6, granule);
  StoreWord(page, 14, 123);
  StoreWord(page, 18, sequence);
  page[26] = static_cast<uint8_t>(lacing.size());
  page.insert(page.end(), lacing.begin(), lacing.end());
  page.insert(page.end(), body.begin(), body.end());
  uint32_t crc = 0;
  for (const uint8_t byte : page) {
    crc ^= uint32_t{byte} << 24;
    for (int bit = 0; bit < 8; ++bit) crc = (crc << 1) ^ ((crc >> 31) ? 0x04c11db7U : 0);
  }
  StoreWord(page, 22, crc);
  stream.insert(stream.end(), page.begin(), page.end());
}

void Signature(Bytes& packet, uint8_t type) {
  packet[0] = type;
  std::copy_n("vorbis", 6, packet.begin() + 1);
}

struct OggFixture {
  Bytes bytes;
  uint32_t second_audio_page = 0;
  uint32_t continued_audio_page = 0;

  OggFixture() {
    Bytes id(30, 0);
    Signature(id, 1);
    id[11] = 2;
    StoreWord(id, 12, 48000);
    id[28] = 0xb8;
    id[29] = 1;
    Page(bytes, 0, 2, 0, std::array<uint8_t, 1>{30}, id);

    Bytes comment(16, 0);
    Signature(comment, 3);
    comment.back() = 1;
    // This fixture exercises the Ogg envelope and the two-mode setup suffix.
    // The packet bodies are synthetic and are never submitted to a decoder.
    Bytes setup(19, 0);
    Signature(setup, 5);
    setup[7] = 1;       // two modes
    setup[12] = 0x80;   // second mode uses the long block
    setup[18] = 1;      // framing bit after 6 + 2 * 41 setup bits
    comment.insert(comment.end(), setup.begin(), setup.end());
    Page(bytes, 1, 0, 0, std::array<uint8_t, 2>{16, 19}, comment);

    Page(bytes, 2, 0, 128, std::array<uint8_t, 2>{1, 1}, Bytes(2, 0));
    second_audio_page = static_cast<uint32_t>(bytes.size());
    Bytes lacing(20, 1);
    lacing.push_back(255);
    Page(bytes, 3, 0, 20160, lacing, Bytes(20 + 255, 2));
    continued_audio_page = static_cast<uint32_t>(bytes.size());
    Page(bytes, 4, 1, 40640, Bytes(20, 1), Bytes(20, 2));
    Page(bytes, 5, 4, 42140, std::array<uint8_t, 2>{1, 1}, Bytes(2, 2));
  }
};

void Write(const fs::path& path, const Bytes& bytes) {
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  CHECK_TRUE(file.good());
}

Bytes Read(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>{file}, {});
}

Bytes Wave(uint32_t rate, uint16_t channels, uint32_t frames, uint16_t tone_channel = 0) {
  Bytes output(44 + frames * channels * 2);
  std::copy_n("RIFF", 4, output.begin());
  StoreWord(output, 4, static_cast<uint32_t>(output.size() - 8));
  std::copy_n("WAVEfmt ", 8, output.begin() + 8);
  StoreWord(output, 16, 16);
  output[20] = 1;
  output[22] = static_cast<uint8_t>(channels);
  StoreWord(output, 24, rate);
  StoreWord(output, 28, rate * channels * 2);
  output[32] = static_cast<uint8_t>(channels * 2);
  output[34] = 16;
  std::copy_n("data", 4, output.begin() + 36);
  StoreWord(output, 40, frames * channels * 2);
  for (uint32_t frame = 0; frame < frames; ++frame) {
    const auto tone = static_cast<int16_t>(12000 * std::sin(2 * std::numbers::pi * frame * 440 / rate));
    for (uint16_t channel = 0; channel < channels; ++channel) {
      const auto sample = static_cast<uint16_t>(channel == tone_channel ? tone : 0);
      const size_t offset = 44 + (static_cast<size_t>(frame) * channels + channel) * 2;
      output[offset] = static_cast<uint8_t>(sample);
      output[offset + 1] = static_cast<uint8_t>(sample >> 8);
    }
  }
  return output;
}

// Equivalent to the stereo 48 kHz WAV fixture, with an odd-length metadata
// chunk and an SSND offset to exercise both IFF alignment rules.
Bytes AiffFromWave(const Bytes& wave, uint32_t frames) {
  const auto number = [](Bytes& bytes, uint64_t value, unsigned width) {
    for (unsigned i = width; i > 0; --i) {
      bytes.push_back(static_cast<uint8_t>(value >> ((i - 1) * 8)));
    }
  };
  Bytes contents{'A', 'I', 'F', 'F', 'A', 'N', 'N', 'O'};
  number(contents, 1, 4);
  contents.insert(contents.end(), {'x', 0, 'C', 'O', 'M', 'M'});
  number(contents, 18, 4);
  number(contents, 2, 2);
  number(contents, frames, 4);
  number(contents, 16, 2);
  number(contents, 16383 + 15, 2);
  number(contents, uint64_t{48000} << 48, 8);
  contents.insert(contents.end(), {'S', 'S', 'N', 'D'});
  number(contents, 10 + frames * 4, 4);
  number(contents, 2, 4);
  number(contents, 0, 4);
  contents.insert(contents.end(), {0xA5, 0xA5});
  for (size_t i = 44; i < wave.size(); i += 2) {
    contents.insert(contents.end(), {wave[i + 1], wave[i]});
  }
  Bytes output{'F', 'O', 'R', 'M'};
  number(output, contents.size(), 4);
  output.insert(output.end(), contents.begin(), contents.end());
  return output;
}

void CheckStemEnergy(const fs::path& source, uint32_t expected_samples, bool split = false) {
#ifdef _WIN32
  FILE* input = nullptr;
  _wfopen_s(&input, source.c_str(), L"rb");
#else
  FILE* input = std::fopen(source.c_str(), "rb");
#endif
  if (!input) {
    Fail(__FILE__, __LINE__, "cannot open generated Vorbis stream");
    return;
  }
  OggVorbis_File decoder{};
  if (ov_open(input, &decoder, nullptr, 0) != 0) {
    std::fclose(input);
    Fail(__FILE__, __LINE__, "cannot decode generated Vorbis stream");
    return;
  }

  constexpr size_t kChannels = 6;
  const int channels = ov_info(&decoder, 0)->channels;
  CHECK_EQ(channels, kChannels);
  if (channels != kChannels) {
    ov_clear(&decoder);
    return;
  }
  CHECK_EQ(ov_pcm_total(&decoder, 0), expected_samples);
  std::array<double, kChannels> first{};
  std::array<double, kChannels> last{};
  uint32_t position = 0;
  long frames = 0;
  float** buffer = nullptr;
  while ((frames = ov_read_float(&decoder, &buffer, 2048, nullptr)) > 0) {
    for (long frame = 0; frame < frames; ++frame, ++position) {
      for (size_t channel = 0; channel < kChannels; ++channel) {
        const double value = buffer[channel][frame];
        if (position > 1000 && position < 4000) first[channel] += value * value;
        if (position > 20000 && position < 23000) last[channel] += value * value;
      }
    }
  }
  ov_clear(&decoder);
  CHECK_EQ(frames, 0);
  CHECK_EQ(position, expected_samples);
  if (split) {
    // Each split pair contributes opposite channels. The short drum and both
    // vocals have ended by the second window. Rhythm lasts with the backing.
    for (double energy : first) CHECK_TRUE(energy > 100);
    CHECK_TRUE(last[0] < 0.01 && last[1] > 100 && last[2] < 0.01 && last[3] < 0.01);
    CHECK_TRUE(last[4] > 100 && last[5] > 100);
    return;
  }
  // Drums are absent, the mono guitar is short, and only the left backing
  // channel contains a signal. Compare inside each segment to avoid bleed
  // from the lossy codec at the stem's trailing boundary.
  CHECK_TRUE(first[0] < 0.01 && first[1] < 0.01);
  CHECK_TRUE(first[2] > 100 && first[3] > 100);
  CHECK_TRUE(std::abs(first[2] - first[3]) < 0.5);
  CHECK_TRUE(first[4] > 100 && first[5] < 0.01);
  CHECK_TRUE(last[0] < 0.01 && last[1] < 0.01 && last[2] < 0.01 && last[3] < 0.01);
  CHECK_TRUE(last[4] > 100 && last[5] < 0.01);
}

}  // namespace

int main() {
  const auto root = fs::temp_directory_path() /
      ("rb-blitz-native-audio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  if (!fs::create_directory(root)) return 1;
  const auto source = root / "song.ogg";
  const auto destination = root / "song.mogg";
  OggFixture fixture;
  std::string error;

  BeginCase("v10 map preserves Ogg bytes and primes the decoder at each anchor");
  Write(source, fixture.bytes);
  if (const auto audio = WrapNativeSongVorbis(source, destination, error)) {
    CHECK_EQ(audio->channels, 2);
    CHECK_EQ(audio->sample_rate, 48000);
    CHECK_EQ(audio->samples, 42140);
    CHECK_EQ(audio->DurationMs(), 877);
    const auto mogg = Read(destination);
    const uint32_t payload = 20 + 3 * 8;
    CHECK_EQ(WordAt(mogg, 0), 10);
    CHECK_EQ(WordAt(mogg, 4), payload);
    CHECK_EQ(WordAt(mogg, 8), 16);
    CHECK_EQ(WordAt(mogg, 12), 20000);
    CHECK_EQ(WordAt(mogg, 16), 3);
    CHECK_EQ(WordAt(mogg, 20), 0);
    CHECK_EQ(WordAt(mogg, 24), 0);
    CHECK_EQ(WordAt(mogg, 28), fixture.second_audio_page);
    CHECK_EQ(WordAt(mogg, 32), 704);
    CHECK_EQ(WordAt(mogg, 36), fixture.continued_audio_page);
    CHECK_EQ(WordAt(mogg, 40), 22208);
    CHECK_TRUE(std::equal(mogg.begin() + payload, mogg.end(), fixture.bytes.begin(), fixture.bytes.end()));
  } else {
    Fail(__FILE__, __LINE__, error);
  }

  BeginCase("an existing destination is preserved");
  const auto wrapped = Read(destination);
  BeginCase("Legacy plain MOGG seek maps normalize without changing Ogg bytes");
  auto legacy = wrapped;
  StoreWord(legacy, 8, 14);
  const auto legacy_source = root / "legacy.mogg";
  const auto normalized_legacy = root / "legacy-normalized.mogg";
  Write(legacy_source, legacy);
  CHECK_TRUE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, normalized_legacy, error));
  CHECK_TRUE(Read(normalized_legacy) == wrapped);
  BeginCase("a rebuilt prefix and the original payload equal the fully normalized MOGG");
  const auto prefix = root / "stream-prefix.mogg";
  uint32_t offset = 0;
  CHECK_TRUE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, prefix, error, {}, &offset));
  auto combined = Read(prefix);
  CHECK_EQ(offset, WordAt(legacy, 4));
  CHECK_EQ(combined.size(), WordAt(wrapped, 4));
  if (offset < legacy.size()) combined.insert(combined.end(), legacy.begin() + offset, legacy.end());
  CHECK_TRUE(combined == wrapped);
  fs::remove(prefix);
  for (uint32_t version : {15u, 17u}) {
    StoreWord(legacy, 8, version);
    Write(legacy_source, legacy);
    CHECK_TRUE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, prefix, error));
    CHECK_TRUE(Read(prefix) == wrapped);
    fs::remove(prefix);
  }
  StoreWord(legacy, 8, 18);
  Write(legacy_source, legacy);
  CHECK_FALSE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, root / "invalid-map.mogg", error));
  CHECK_FALSE(fs::exists(root / "invalid-map.mogg"));
  BeginCase("Only RB4 may close a verified page before a damaged final page");
  auto damaged = wrapped;
  damaged.back() ^= 1;
  Write(legacy_source, damaged);
  CHECK_FALSE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, prefix, error));
  const auto repaired = rb_blitz::fs::PrepareNativeSongMogg(legacy_source, prefix, error, {}, &offset, true);
  CHECK_TRUE(repaired && repaired->recovered_tail && repaired->samples == 40640);
  CHECK_EQ(offset, 0);
  CHECK_TRUE(Read(legacy_source) == damaged);
  auto verified = rb_blitz::fs::PrepareNativeSongMogg(prefix, root / "verified.mogg", error);
  CHECK_TRUE(verified && !verified->recovered_tail && verified->samples == 40640);
  fs::remove(prefix);
  damaged[WordAt(damaged, 4) + fixture.second_audio_page + 22] ^= 1;
  Write(legacy_source, damaged);
  CHECK_FALSE(rb_blitz::fs::PrepareNativeSongMogg(legacy_source, prefix, error, {}, &offset, true));
  CHECK_FALSE(fs::exists(prefix));
  fs::remove(legacy_source);
  fs::remove(normalized_legacy);
  CHECK_FALSE(WrapNativeSongVorbis(source, destination, error).has_value());
  CHECK_TRUE(Read(destination) == wrapped);

  BeginCase("a corrupt or chained Ogg never publishes a MOGG");
  const auto bad_destination = root / "bad.mogg";
  Bytes corrupt = fixture.bytes;
  corrupt.back() ^= 1;
  Write(source, corrupt);
  CHECK_FALSE(WrapNativeSongVorbis(source, bad_destination, error).has_value());
  CHECK_FALSE(fs::exists(bad_destination));
  corrupt = fixture.bytes;
  corrupt.insert(corrupt.end(), fixture.bytes.begin(), fixture.bytes.end());
  Write(source, corrupt);
  CHECK_FALSE(WrapNativeSongVorbis(source, bad_destination, error).has_value());
  CHECK_FALSE(fs::exists(bad_destination));

  BeginCase("a single stereo Vorbis mix keeps its original bytes and channel pair");
  Write(source, fixture.bytes);
  const std::array backing{NativeSongAudioSource{NativeSongAudioRole::kBacking, source}};
  if (const auto audio = PrepareNativeSongAudio(backing, bad_destination, error)) {
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kBacking), 0);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kGuitar), -1);
    CHECK_TRUE(Read(bad_destination) == wrapped);
  } else {
    Fail(__FILE__, __LINE__, error);
  }

  BeginCase("mixed-rate stems retain assigned channels, mono pairing and longest duration");
  const auto guitar = root / "guitar.wav";
  const auto mix = root / "song.wav";
  const auto encoded = root / "stems.mogg";
  const auto extracted = root / "stems.ogg";
  const auto guitar_wav = Wave(44100, 1, 8820);
  const auto mix_wav = Wave(48000, 2, 24001);
  Write(guitar, guitar_wav);
  Write(mix, mix_wav);
  const std::array stems{
      NativeSongAudioSource{NativeSongAudioRole::kBacking, mix},
      NativeSongAudioSource{NativeSongAudioRole::kGuitar, guitar},
      NativeSongAudioSource{NativeSongAudioRole::kDrums, {}},
  };
  if (const auto audio = PrepareNativeSongAudio(stems, encoded, error)) {
    CHECK_EQ(audio->channels, 6);
    CHECK_EQ(audio->sample_rate, 48000);
    CHECK_EQ(audio->samples, 24001);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kDrums), 0);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kGuitar), 2);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kBacking), 4);
    const auto mogg = Read(encoded);
    const auto offset = WordAt(mogg, 4);
    Write(extracted, Bytes(mogg.begin() + offset, mogg.end()));
    CheckStemEnergy(extracted, 24001);
  } else {
    Fail(__FILE__, __LINE__, error);
  }
  CHECK_TRUE(Read(guitar) == guitar_wav);
  CHECK_TRUE(Read(mix) == mix_wav);

  BeginCase("numbered drums and vocals sum into isolated pairs and rhythm remains audible");
  const auto short_left = root / "drums_1.wav";
  const auto long_right = root / "drums_2.wav";
  const auto short_right = root / "vocals_2.wav";
  const auto split_output = root / "split.mogg";
  Write(short_left, Wave(44100, 2, 8820));
  Write(long_right, Wave(48000, 2, 24001, 1));
  Write(short_right, Wave(48000, 2, 9600, 1));
  const std::array split{
      NativeSongAudioSource{NativeSongAudioRole::kDrums, short_left, 1},
      NativeSongAudioSource{NativeSongAudioRole::kDrums, long_right, 2},
      NativeSongAudioSource{NativeSongAudioRole::kVocals, short_left, 1},
      NativeSongAudioSource{NativeSongAudioRole::kVocals, short_right, 2},
      NativeSongAudioSource{NativeSongAudioRole::kBacking, mix},
      NativeSongAudioSource{NativeSongAudioRole::kBacking, long_right, 1},
  };
  if (const auto audio = PrepareNativeSongAudio(split, split_output, error)) {
    CHECK_EQ(audio->channels, 6);
    CHECK_EQ(audio->sample_rate, 48000);
    CHECK_EQ(audio->samples, 24001);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kDrums), 0);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kVocals), 2);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kBacking), 4);
    const auto mogg = Read(split_output);
    const auto offset = WordAt(mogg, 4);
    Write(extracted, Bytes(mogg.begin() + offset, mogg.end()));
    CheckStemEnergy(extracted, 24001, true);
  } else {
    Fail(__FILE__, __LINE__, error);
  }

  BeginCase("signed big-endian AIFF with an SSND offset preserves the WAV fixture's PCM");
  const auto aiff = root / "rhythm.aiff";
  const auto aiff_mogg = root / "aiff.mogg";
  const auto wave_mogg = root / "wave.mogg";
  const auto aiff_bytes = AiffFromWave(mix_wav, 24001);
  Write(aiff, aiff_bytes);
  const std::array aiff_mix{NativeSongAudioSource{NativeSongAudioRole::kBacking, aiff, 1}};
  const std::array wave_mix{NativeSongAudioSource{NativeSongAudioRole::kBacking, mix}};
  if (const auto audio = PrepareNativeSongAudio(aiff_mix, aiff_mogg, error)) {
    CHECK_EQ(audio->channels, 2);
    CHECK_EQ(audio->sample_rate, 48000);
    CHECK_EQ(audio->samples, 24001);
    CHECK_EQ(audio->FirstChannel(NativeSongAudioRole::kBacking), 0);
    CHECK_TRUE(PrepareNativeSongAudio(wave_mix, wave_mogg, error).has_value());
    CHECK_TRUE(Read(aiff_mogg) == Read(wave_mogg));
  } else {
    Fail(__FILE__, __LINE__, error);
  }
  CHECK_TRUE(Read(aiff) == aiff_bytes);

  BeginCase("corrupt and cancelled PCM preparation leaves staging empty");
  const auto failed = root / "failed.mogg";
  const auto failed_temporary = root / "failed.mogg.encoding.ogg";
  const auto broken = root / "broken.wav";
  Write(broken, Bytes(mix_wav.begin(), mix_wav.end() - 15));
  const std::array damaged{NativeSongAudioSource{NativeSongAudioRole::kBacking, broken}};
  CHECK_FALSE(PrepareNativeSongAudio(damaged, failed, error).has_value());
  CHECK_FALSE(fs::exists(failed));
  CHECK_FALSE(fs::exists(failed_temporary));
  Write(aiff, Bytes(aiff_bytes.begin(), aiff_bytes.end() - 1));
  CHECK_FALSE(PrepareNativeSongAudio(aiff_mix, failed, error).has_value());
  CHECK_FALSE(fs::exists(failed));
  CHECK_FALSE(fs::exists(failed_temporary));
  std::stop_source cancellation;
  cancellation.request_stop();
  CHECK_FALSE(PrepareNativeSongAudio(stems, failed, error, cancellation.get_token()).has_value());
  CHECK_FALSE(fs::exists(failed_temporary));

  std::error_code ignored;
  for (const auto& item : {source, destination, bad_destination, guitar, mix, encoded, extracted,
                           failed, failed_temporary, broken, short_left, long_right, short_right,
                           split_output, aiff, aiff_mogg, wave_mogg}) {
    fs::remove(item, ignored);
  }
  fs::remove(root, ignored);
  return Finish();
}
