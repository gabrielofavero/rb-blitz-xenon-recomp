// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_audio.h"

#include <miniaudio.h>
#include <opusfile.h>
#include <vorbis/vorbisenc.h>
#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace rb_blitz::fs {
namespace {

namespace disk = std::filesystem;

constexpr size_t kReadFrames = 4096;
constexpr uint64_t kMaxInputBytes = 256ull * 1024 * 1024;
constexpr uint64_t kMaxEncodedBytes = kMaxInputBytes;
constexpr uint64_t kMaxSamples = (60000 - 20) / 8 * uint64_t{20000};  // v10 seek map capacity
constexpr size_t kRoleCount = static_cast<size_t>(NativeSongAudioRole::kCount);

enum class Codec { kPcmDecoder, kWave, kAiff, kFlac, kVorbis, kStereoVorbis, kOpus };

Codec ProbeCodec(const disk::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::array<unsigned char, 27> header{};
  std::array<unsigned char, 255> lacing{};
  std::array<unsigned char, 12> packet{};
  if (!input.read(reinterpret_cast<char*>(header.data()), header.size())) return Codec::kPcmDecoder;
  if (std::equal(header.begin(), header.begin() + 4, "RIFF") &&
      std::equal(header.begin() + 8, header.begin() + 12, "WAVE")) {
    return Codec::kWave;
  }
  if (std::equal(header.begin(), header.begin() + 4, "FORM") &&
      std::equal(header.begin() + 8, header.begin() + 12, "AIFF")) {
    return Codec::kAiff;
  }
  if (std::equal(header.begin(), header.begin() + 4, "fLaC")) return Codec::kFlac;
  if (!std::equal(header.begin(), header.begin() + 4, "OggS")) return Codec::kPcmDecoder;
  if (!input.read(reinterpret_cast<char*>(lacing.data()), header.back()) || lacing[0] < packet.size() ||
      !input.read(reinterpret_cast<char*>(packet.data()), packet.size())) {
    return Codec::kPcmDecoder;
  }
  if (packet[0] == 1 && std::equal(packet.begin() + 1, packet.begin() + 7, "vorbis")) {
    return packet[11] == 2 ? Codec::kStereoVorbis : Codec::kVorbis;
  }
  return std::equal(packet.begin(), packet.begin() + 8, "OpusHead") ? Codec::kOpus : Codec::kPcmDecoder;
}

uint32_t RiffSize(const unsigned char* bytes) {
  return uint32_t{bytes[0]} | (uint32_t{bytes[1]} << 8) | (uint32_t{bytes[2]} << 16) |
         (uint32_t{bytes[3]} << 24);
}

// Some PCM readers clamp the data chunk to EOF. Check the RIFF envelope so a
// partially copied stream fails instead of silently shortening the song.
bool CheckWaveEnvelope(const disk::path& path, uint64_t size) {
  std::ifstream input(path, std::ios::binary);
  std::array<unsigned char, 12> riff{};
  if (!input.read(reinterpret_cast<char*>(riff.data()), riff.size())) return false;
  const uint64_t limit = 8ull + RiffSize(riff.data() + 4);
  if (limit > size || limit < riff.size()) return false;
  uint64_t offset = riff.size();
  for (size_t chunks = 0; chunks < 16384 && offset < limit; ++chunks) {
    std::array<unsigned char, 8> header{};
    if (limit - offset < header.size() ||
        !input.read(reinterpret_cast<char*>(header.data()), header.size())) {
      return false;
    }
    const uint64_t bytes = RiffSize(header.data() + 4);
    const uint64_t padded_bytes = bytes + (bytes & 1);
    offset += header.size() + padded_bytes;
    if (offset > limit) return false;
    if (std::equal(header.begin(), header.begin() + 4, "data")) return bytes > 0;
    input.seekg(static_cast<std::streamoff>(padded_bytes), std::ios::cur);
  }
  return false;
}

uint64_t AiffNumber(std::span<const unsigned char> bytes) {
  uint64_t value = 0;
  for (const unsigned char byte : bytes) value = (value << 8) | byte;
  return value;
}

struct AiffInfo {
  uint32_t channels = 0;
  uint32_t sample_rate = 0;
  uint32_t frames = 0;
  uint32_t sample_bytes = 0;
};

std::optional<AiffInfo> OpenAiff(FILE* file, uint64_t file_size) {
  std::array<unsigned char, 12> form{};
  if (std::fread(form.data(), 1, form.size(), file) != form.size() ||
      !std::equal(form.begin(), form.begin() + 4, "FORM") ||
      !std::equal(form.begin() + 8, form.end(), "AIFF")) return {};
  const uint64_t limit = 8 + AiffNumber(std::span(form).subspan(4, 4));
  if (limit > file_size || limit < form.size()) return {};

  std::optional<AiffInfo> info;
  uint64_t data_offset = 0;
  uint64_t data_bytes = 0;
  uint64_t offset = form.size();
  for (size_t chunks = 0; chunks < 16384 && offset < limit; ++chunks) {
    // Input size is bounded below the range of fseek on every target.
    std::array<unsigned char, 8> header{};
    if (limit - offset < header.size() || std::fseek(file, static_cast<long>(offset), SEEK_SET) != 0 ||
        std::fread(header.data(), 1, header.size(), file) != header.size()) return {};
    const uint64_t bytes = AiffNumber(std::span(header).last(4));
    offset += header.size();
    const uint64_t padded_bytes = bytes + (bytes & 1);
    if (limit - offset < padded_bytes) return {};

    if (std::equal(header.begin(), header.begin() + 4, "COMM")) {
      std::array<unsigned char, 18> chunk{};
      if (info || bytes != chunk.size() ||
          std::fread(chunk.data(), 1, chunk.size(), file) != chunk.size()) return {};
      const auto raw = std::span(chunk);
      const auto channels = AiffNumber(raw.first(2));
      const auto frames = AiffNumber(raw.subspan(2, 4));
      const auto bits = AiffNumber(raw.subspan(6, 2));
      const auto exponent = AiffNumber(raw.subspan(8, 2));
      const auto mantissa = AiffNumber(raw.last(8));
      // AIFF's 80-bit big-endian extended float has an explicit integer bit.
      // Admit normalized, positive integer sample rates representable in 32 bits.
      constexpr uint64_t kExponentBias = 16383;
      if (exponent < kExponentBias || exponent > kExponentBias + 31 || !(mantissa >> 63)) return {};
      const auto shift = 63 - (exponent - kExponentBias);
      const auto rate = mantissa >> shift;
      if ((rate << shift) != mantissa || channels < 1 || channels > 2 ||
          frames == 0 || frames > kMaxSamples ||
          (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return {};
      info = AiffInfo{static_cast<uint32_t>(channels), static_cast<uint32_t>(rate),
                      static_cast<uint32_t>(frames), static_cast<uint32_t>(bits / 8)};
    } else if (std::equal(header.begin(), header.begin() + 4, "SSND")) {
      std::array<unsigned char, 8> chunk{};
      if (data_offset != 0 || bytes < chunk.size() ||
          std::fread(chunk.data(), 1, chunk.size(), file) != chunk.size()) return {};
      const uint64_t skip = AiffNumber(std::span(chunk).first(4));
      if (skip > bytes - chunk.size()) return {};
      data_offset = offset + chunk.size() + skip;
      data_bytes = bytes - chunk.size() - skip;
    }
    offset += padded_bytes;
  }
  if (offset != limit || !info || data_offset == 0 ||
      data_bytes < uint64_t{info->frames} * info->channels * info->sample_bytes ||
      std::fseek(file, static_cast<long>(data_offset), SEEK_SET) != 0) return {};
  return info;
}

float AiffSample(std::span<const unsigned char> bytes) {
  const uint64_t raw = AiffNumber(bytes);
  const int64_t maximum = int64_t{1} << (bytes.size() * 8 - 1);
  int64_t signed_sample = static_cast<int64_t>(raw);
  if (signed_sample >= maximum) signed_sample -= maximum * 2;
  return static_cast<float>(signed_sample) / static_cast<float>(maximum);
}

struct CloseFile {
  void operator()(FILE* file) const { std::fclose(file); }
};

FILE* OpenBinaryFile(const disk::path& path) {
#ifdef _WIN32
  FILE* file = nullptr;
  return _wfopen_s(&file, path.c_str(), L"rb") == 0 ? file : nullptr;
#else
  return std::fopen(path.c_str(), "rb");
#endif
}

const OpusFileCallbacks kOpusCallbacks{
    [](void* source, unsigned char* buffer, int bytes) -> int {
      auto* file = static_cast<FILE*>(source);
      const auto read = std::fread(buffer, 1, static_cast<size_t>(bytes), file);
      return std::ferror(file) ? -1 : static_cast<int>(read);
    },
    [](void* source, opus_int64 offset, int origin) -> int {
#ifdef _WIN32
      return _fseeki64(static_cast<FILE*>(source), offset, origin);
#else
      return fseeko(static_cast<FILE*>(source), offset, origin);
#endif
    },
    [](void* source) -> opus_int64 {
#ifdef _WIN32
      return _ftelli64(static_cast<FILE*>(source));
#else
      return ftello(static_cast<FILE*>(source));
#endif
    },
    nullptr,
};

struct ClosePcmDecoder {
  void operator()(ma_decoder* decoder) const {
    ma_decoder_uninit(decoder);
    delete decoder;
  }
};

struct CloseVorbis {
  void operator()(OggVorbis_File* decoder) const {
    ov_clear(decoder);
    delete decoder;
  }
};

// The selected decoder exposes source-rate float stereo frames. Ogg decoders
// account for codec delay and the final granule position themselves.
class Decoder {
 public:
  bool Open(const disk::path& path, Codec codec, std::string& error) {
    std::error_code ec;
    const uint64_t bytes = disk::file_size(path, ec);
    if (ec || bytes == 0 || bytes > kMaxInputBytes) {
      error = "audio source file is missing, empty or exceeds the size limit";
      return false;
    }
    if (codec == Codec::kWave && !CheckWaveEnvelope(path, bytes)) {
      error = "WAV source has a missing or truncated RIFF data chunk";
      return false;
    }
    const bool is_ogg = codec == Codec::kVorbis || codec == Codec::kStereoVorbis || codec == Codec::kOpus;
    if (is_ogg || codec == Codec::kAiff) {
      file_.reset(OpenBinaryFile(path));
      if (!file_) {
        error = "cannot open audio source";
        return false;
      }
    }

    if (codec == Codec::kAiff) {
      aiff_ = OpenAiff(file_.get(), bytes);
      if (!aiff_) {
        error = "AIFF source is truncated or uses an unsupported PCM layout";
        return false;
      }
      channels_ = aiff_->channels;
      rate_ = aiff_->sample_rate;
      total_ = aiff_->frames;
    } else if (codec == Codec::kVorbis || codec == Codec::kStereoVorbis) {
      auto decoder = std::make_unique<OggVorbis_File>();
      if (ov_open_callbacks(file_.get(), decoder.get(), nullptr, 0, OV_CALLBACKS_NOCLOSE) != 0) {
        error = "invalid Vorbis audio";
        return false;
      }
      vorbis_.reset(decoder.release());
      if (ov_streams(vorbis_.get()) != 1) {
        error = "chained Vorbis audio is unsupported";
        return false;
      }
      const vorbis_info* info = ov_info(vorbis_.get(), 0);
      channels_ = static_cast<uint32_t>(info->channels);
      rate_ = static_cast<uint32_t>(info->rate);
      total_ = ov_pcm_total(vorbis_.get(), 0);
    } else if (codec == Codec::kOpus) {
      int status = 0;
      opus_.reset(op_open_callbacks(file_.get(), &kOpusCallbacks, nullptr, 0, &status));
      if (!opus_ || op_link_count(opus_.get()) != 1) {
        error = "invalid or chained Ogg Opus audio";
        return false;
      }
      channels_ = static_cast<uint32_t>(op_channel_count(opus_.get(), 0));
      rate_ = 48000;
      total_ = op_pcm_total(opus_.get(), 0);
    } else {
      auto decoder = std::make_unique<ma_decoder>();
      const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
#ifdef _WIN32
      const ma_result result = ma_decoder_init_file_w(path.c_str(), &config, decoder.get());
#else
      const ma_result result = ma_decoder_init_file(path.c_str(), &config, decoder.get());
#endif
      if (result != MA_SUCCESS) {
        error = "audio is corrupt or uses an unsupported codec";
        return false;
      }
      pcm_.reset(decoder.release());
      if (ma_decoder_get_data_format(pcm_.get(), nullptr, &channels_, &rate_, nullptr, 0) != MA_SUCCESS) {
        error = "cannot read audio stream format";
        return false;
      }
      // WAV and FLAC have inexpensive declared lengths. MP3 without a Xing
      // frame count requires a full scan, so let its decoder stream to EOF.
      if (codec == Codec::kWave || codec == Codec::kFlac) {
        ma_uint64 frames = 0;
        if (ma_decoder_get_length_in_pcm_frames(pcm_.get(), &frames) == MA_SUCCESS && frames > 0) {
          if (frames > kMaxSamples) {
            error = "audio source exceeds the MOGG sample limit";
            return false;
          }
          total_ = static_cast<int64_t>(frames);
        }
      }
    }

    if (channels_ < 1 || channels_ > 2 || (rate_ != 44100 && rate_ != 48000)) {
      error = "each audio source must be mono or stereo at 44.1 or 48 kHz";
      return false;
    }
    if ((is_ogg && total_ <= 0) || total_ > static_cast<int64_t>(kMaxSamples)) {
      error = "Ogg audio duration is missing or exceeds the MOGG sample limit";
      return false;
    }
    return true;
  }

  uint32_t Rate() const { return rate_; }

  // Returns zero at EOF and -1 for invalid data.
  int Read(std::span<float> left, std::span<float> right) {
    int samples = 0;
    if (aiff_) {
      const size_t width = aiff_->sample_bytes;
      const size_t frame_bytes = width * channels_;
      const size_t frames = std::min(left.size(), static_cast<size_t>(total_ - read_));
      std::array<unsigned char, kReadFrames * 8> pcm;
      if (std::fread(pcm.data(), frame_bytes, frames, file_.get()) != frames) return -1;
      for (size_t i = 0; i < frames; ++i) {
        const auto frame = std::span(pcm).subspan(i * frame_bytes, frame_bytes);
        left[i] = AiffSample(frame.first(width));
        right[i] = AiffSample(frame.last(width));
      }
      samples = static_cast<int>(frames);
    } else if (vorbis_) {
      float** planes = nullptr;
      const long result = ov_read_float(vorbis_.get(), &planes, static_cast<int>(left.size()), nullptr);
      if (result < 0) return -1;
      samples = static_cast<int>(result);
      if (samples > 0) {
        std::copy_n(planes[0], samples, left.begin());
        std::copy_n(planes[channels_ - 1], samples, right.begin());
      }
    } else {
      if (opus_) {
        samples = op_read_float(opus_.get(), interleaved_.data(),
                                static_cast<int>(left.size() * channels_), nullptr);
        if (samples < 0) return -1;
      } else {
        ma_uint64 decoded = 0;
        const auto result = ma_decoder_read_pcm_frames(pcm_.get(), interleaved_.data(), left.size(), &decoded);
        if (result != MA_SUCCESS && result != MA_AT_END) return -1;
        samples = static_cast<int>(decoded);
      }
      for (int i = 0; i < samples; ++i) {
        left[i] = interleaved_[i * channels_];
        right[i] = interleaved_[i * channels_ + channels_ - 1];
      }
    }
    for (int i = 0; i < samples; ++i) {
      if (!std::isfinite(left[i]) || !std::isfinite(right[i])) return -1;
      left[i] = std::clamp(left[i], -1.0f, 1.0f);
      right[i] = std::clamp(right[i], -1.0f, 1.0f);
    }
    read_ += samples;
    if (total_ >= 0 && (read_ > total_ || (samples == 0 && read_ != total_))) return -1;
    return samples;
  }

 private:
  std::unique_ptr<FILE, CloseFile> file_;
  std::optional<AiffInfo> aiff_;
  std::unique_ptr<ma_decoder, ClosePcmDecoder> pcm_;
  std::unique_ptr<OggVorbis_File, CloseVorbis> vorbis_;
  std::unique_ptr<OggOpusFile, decltype(&op_free)> opus_{nullptr, op_free};
  std::array<float, kReadFrames * 2> interleaved_{};
  uint32_t channels_ = 0;
  uint32_t rate_ = 0;
  int64_t read_ = 0;
  int64_t total_ = -1;
};

class Stem {
 public:
  bool Open(const disk::path& path, std::string& error) { return decoder_.Open(path, ProbeCodec(path), error); }
  uint32_t Rate() const { return decoder_.Rate(); }

  int Fill(float* left, float* right, uint32_t output_rate, uint64_t output_start) {
    // Integer phase keeps all files on their authored sample clock. Output is
    // always at the fastest input rate, so a step advances by at most one frame.
    const uint32_t input_rate = Rate();
    const uint64_t position = output_start * input_rate;
    uint64_t frame = position / output_rate;
    uint32_t fraction = static_cast<uint32_t>(position % output_rate);
    for (size_t i = 0; i < kReadFrames; ++i) {
      Sample first, next;
      if (!At(frame, first)) return read_failed_ ? -1 : static_cast<int>(i);
      if (fraction != 0) {
        const bool has_next = At(frame + 1, next);
        if (read_failed_) return -1;
        if (has_next) {
          const float weight = static_cast<float>(fraction) / static_cast<float>(output_rate);
          first.left = std::lerp(first.left, next.left, weight);
          first.right = std::lerp(first.right, next.right, weight);
        }
      }
      left[i] = first.left;
      right[i] = first.right;
      fraction += input_rate;
      if (fraction >= output_rate) {
        fraction -= output_rate;
        ++frame;
      }
    }
    return static_cast<int>(kReadFrames);
  }

 private:
  struct Sample {
    float left = 0;
    float right = 0;
  };

  bool At(uint64_t index, Sample& sample) {
    if (index + 1 == start_ && start_ != 0) {
      sample = previous_;
      return true;
    }
    while (index >= start_ + size_) {
      if (end_) return false;
      if (size_ != 0) previous_ = {left_[size_ - 1], right_[size_ - 1]};
      start_ += size_;
      const int frames = decoder_.Read(left_, right_);
      read_failed_ = frames < 0;
      end_ = frames <= 0;
      size_ = end_ ? 0 : static_cast<size_t>(frames);
    }
    const size_t offset = static_cast<size_t>(index - start_);
    sample = {left_[offset], right_[offset]};
    return true;
  }

  Decoder decoder_;
  std::array<float, kReadFrames> left_{};
  std::array<float, kReadFrames> right_{};
  Sample previous_;
  uint64_t start_ = 0;
  size_t size_ = 0;
  bool end_ = false;
  bool read_failed_ = false;
};

class VorbisEncoder {
 public:
  explicit VorbisEncoder(std::ostream& output) : output_(output) { vorbis_info_init(&info_); }

  ~VorbisEncoder() {
    if (stream_ready_) ogg_stream_clear(&stream_);
    if (block_ready_) vorbis_block_clear(&block_);
    if (dsp_ready_) vorbis_dsp_clear(&dsp_);
    vorbis_info_clear(&info_);
  }

  bool Open(uint32_t channels, uint32_t rate) {
    constexpr float kQuality = 0.4f;
    if (vorbis_encode_setup_vbr(&info_, static_cast<long>(channels), static_cast<long>(rate), kQuality) != 0) {
      return false;
    }
    if (channels > 2) {
      // These channels carry discrete instrument pairs. In particular, the
      // default six-channel preset filters the sixth channel as a 5.1 LFE.
      int coupled = 0;
      if (vorbis_encode_ctl(&info_, OV_ECTL_COUPLING_SET, &coupled) != 0) return false;
    }
    if (vorbis_encode_setup_init(&info_) != 0 || vorbis_analysis_init(&dsp_, &info_) != 0) return false;
    dsp_ready_ = true;
    if (vorbis_block_init(&dsp_, &block_) != 0) return false;
    block_ready_ = true;
    if (ogg_stream_init(&stream_, 0x424C4954) != 0) return false;
    stream_ready_ = true;

    vorbis_comment comment;
    vorbis_comment_init(&comment);
    std::array<ogg_packet, 3> headers{};
    const int result = vorbis_analysis_headerout(&dsp_, &comment, &headers[0], &headers[1], &headers[2]);
    vorbis_comment_clear(&comment);
    if (result != 0) return false;
    for (auto& header : headers) {
      if (ogg_stream_packetin(&stream_, &header) != 0) return false;
    }
    return WritePages(true);
  }

  float** Buffer() { return vorbis_analysis_buffer(&dsp_, static_cast<int>(kReadFrames)); }

  bool Write(int count) {
    if (vorbis_analysis_wrote(&dsp_, count) != 0) return false;
    while (vorbis_analysis_blockout(&dsp_, &block_) == 1) {
      if (vorbis_analysis(&block_, nullptr) != 0 || vorbis_bitrate_addblock(&block_) != 0) return false;
      ogg_packet packet{};
      while (vorbis_bitrate_flushpacket(&dsp_, &packet) == 1) {
        if (ogg_stream_packetin(&stream_, &packet) != 0 || !WritePages(false)) return false;
      }
    }
    return count != 0 || WritePages(true);
  }

 private:
  bool WritePages(bool flush) {
    ogg_page page{};
    const auto next = flush ? ogg_stream_flush : ogg_stream_pageout;
    while (next(&stream_, &page) != 0) {
      bytes_ += static_cast<uint64_t>(page.header_len) + static_cast<uint64_t>(page.body_len);
      if (bytes_ > kMaxEncodedBytes) return false;
      output_.write(reinterpret_cast<const char*>(page.header), page.header_len);
      output_.write(reinterpret_cast<const char*>(page.body), page.body_len);
      if (!output_) return false;
    }
    return true;
  }

  std::ostream& output_;
  ogg_stream_state stream_{};
  vorbis_info info_{};
  vorbis_dsp_state dsp_{};
  vorbis_block block_{};
  uint64_t bytes_ = 0;
  bool stream_ready_ = false;
  bool dsp_ready_ = false;
  bool block_ready_ = false;
};

struct TemporaryFile {
  disk::path path;
  ~TemporaryFile() {
    std::error_code ec;
    disk::remove(path, ec);
  }
};

using StemsByRole = std::array<std::vector<std::unique_ptr<Stem>>, kRoleCount>;

bool Encode(StemsByRole& stems, NativeSongAudioInfo& layout,
            std::ostream& output, std::string& error, std::stop_token stop) {
  VorbisEncoder encoder(output);
  if (!encoder.Open(layout.channels, layout.sample_rate)) {
    error = "cannot initialize the Vorbis encoder for this audio layout";
    return false;
  }

  std::array<float, kReadFrames> stem_left;
  std::array<float, kReadFrames> stem_right;
  for (;;) {
    if (stop.stop_requested()) {
      error = "audio preparation cancelled";
      return false;
    }
    float** buffer = encoder.Buffer();
    if (!buffer) {
      error = "cannot allocate the Vorbis input buffer";
      return false;
    }
    for (uint32_t channel = 0; channel < layout.channels; ++channel) {
      std::fill_n(buffer[channel], kReadFrames, 0.0f);
    }
    int count = 0;
    for (size_t i = 0; i < stems.size(); ++i) {
      const auto& group = stems[i];
      if (group.empty()) continue;
      const int first = layout.first_channel[i];
      auto* left = buffer[first];
      auto* right = buffer[first + 1];
      for (size_t source = 0; source < group.size(); ++source) {
        const int frames = group[source]->Fill(source == 0 ? left : stem_left.data(),
                                               source == 0 ? right : stem_right.data(),
                                               layout.sample_rate, layout.samples);
        if (frames < 0) {
          error = "audio source has invalid or truncated PCM data";
          return false;
        }
        if (source != 0) {
          for (int frame = 0; frame < frames; ++frame) {
            left[frame] += stem_left[frame];
            right[frame] += stem_right[frame];
          }
        }
        count = std::max(count, frames);
      }
      if (group.size() > 1) {
        for (size_t frame = 0; frame < kReadFrames; ++frame) {
          left[frame] = std::clamp(left[frame], -1.0f, 1.0f);
          right[frame] = std::clamp(right[frame], -1.0f, 1.0f);
        }
      }
    }
    layout.samples += count;
    if (layout.samples > kMaxSamples || !encoder.Write(count)) {
      error = "Vorbis encoding failed or exceeded the output limit";
      return false;
    }
    if (count == 0) return layout.samples != 0;
  }
}

}  // namespace

std::optional<NativeSongAudioInfo> PrepareNativeSongAudio(
    std::span<const NativeSongAudioSource> sources, const disk::path& destination, std::string& error,
    std::stop_token stop) {
  error.clear();
  if (stop.stop_requested()) {
    error = "audio preparation cancelled";
    return std::nullopt;
  }
  std::set<NativeSongAudioStem> selected;
  std::array<bool, kRoleCount> roles{};
  for (const auto& source : sources) {
    if (!source.Stem().IsValid() || !selected.insert(source.Stem()).second) {
      error = "audio layout includes a duplicate or unknown stem";
      return std::nullopt;
    }
    roles[static_cast<size_t>(source.role)] = true;
  }
  if (sources.size() == 1 && sources.front().role == NativeSongAudioRole::kBacking &&
      ProbeCodec(sources.front().path) == Codec::kStereoVorbis) {
    auto audio = WrapNativeSongVorbis(sources.front().path, destination, error, 2, stop);
    if (audio) audio->first_channel[static_cast<size_t>(NativeSongAudioRole::kBacking)] = 0;
    return audio;
  }

  NativeSongAudioInfo layout;
  for (size_t i = 0; i < roles.size(); ++i) {
    if (!roles[i]) continue;
    layout.first_channel[i] = static_cast<int>(layout.channels);
    layout.channels += 2;
  }
  StemsByRole stems;
  for (const auto& source : sources) {
    if (source.path.empty()) continue;
    if (stop.stop_requested()) {
      error = "audio preparation cancelled";
      return std::nullopt;
    }
    auto stem = std::make_unique<Stem>();
    if (!stem->Open(source.path, error)) return std::nullopt;
    layout.sample_rate = std::max(layout.sample_rate, stem->Rate());
    stems[static_cast<size_t>(source.role)].push_back(std::move(stem));
  }
  if (layout.sample_rate == 0) {
    error = "audio layout is missing a source stream";
    return std::nullopt;
  }

  auto temporary_path = destination;
  temporary_path += ".encoding.ogg";
  std::error_code ec;
  if (disk::symlink_status(temporary_path, ec).type() != disk::file_type::not_found ||
      (ec && ec != std::errc::no_such_file_or_directory)) {
    error = "temporary audio path already exists or cannot be inspected";
    return std::nullopt;
  }
  TemporaryFile temporary{std::move(temporary_path)};
  std::ofstream output(temporary.path, std::ios::binary);
  if (!output || !Encode(stems, layout, output, error, stop)) {
    if (error.empty()) error = "cannot encode audio to the temporary Vorbis file";
    return std::nullopt;
  }
  output.close();
  if (!output) {
    error = "cannot finalize the temporary Vorbis file";
    return std::nullopt;
  }
  auto wrapped = WrapNativeSongVorbis(temporary.path, destination, error, layout.channels, stop);
  if (!wrapped) return std::nullopt;
  if (wrapped->samples != layout.samples || wrapped->channels != layout.channels ||
      wrapped->sample_rate != layout.sample_rate) {
    disk::remove(destination, ec);
    error = "encoded audio does not match the prepared channel layout and duration";
    return std::nullopt;
  }
  return layout;
}

}  // namespace rb_blitz::fs
