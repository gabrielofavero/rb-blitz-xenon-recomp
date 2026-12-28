// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <rex/diagnostics/compile_trace.h>
#include <rex/memory/stream.h>
#include <rex/types.h>
#include <rex/xenos/register.h>

namespace rex::gpu {

enum class Pm4Stream : u32 { kPrimary, kIndirect, kDirect };

// Records decoder input in execution order, including visited indirect words,
// and the register state at the preceding swap. This is a packet trace. It
// carries no implicit copy of texture, vertex or GPU-owned EDRAM contents.
class Pm4Capture {
 public:
  static constexpr size_t kPacketBytes = 8 * 1024 * 1024;

  Pm4Capture(std::filesystem::path path, std::string phase, u32 skip_swaps, u32 frame_count)
      : path_(std::move(path)), phase_(std::move(phase)), skip_swaps_(skip_swaps),
        frame_count_(frame_count) {
    bytes_.reserve(kPacketBytes);
  }

  bool recording() const { return first_swap_ && frames_ < frame_count_ && !truncated_; }
  bool started() const { return first_swap_ != 0; }
  const std::filesystem::path& path() const { return path_; }
  u32 frame_count() const { return frames_; }
  size_t packet_bytes() const { return bytes_.size(); }
  bool truncated() const { return truncated_; }

  void OnSwap(u64 swap, const xenos::RegisterFile& registers, u64 bin_select, u64 bin_mask) {
    if (recording()) {
      ++frames_;
      return;
    }
    if (started() || !MatchesPhase()) return;
    if (skip_swaps_) {
      --skip_swaps_;
      return;
    }
    first_swap_ = swap + 1;
    std::memcpy(registers_.data(), registers.values, sizeof(registers.values));
    bin_select_ = bin_select;
    bin_mask_ = bin_mask;
  }

  void Record(memory::RingBuffer& reader, u32 packet, u32 payload_words, Pm4Stream stream,
              u32 stream_address, u32 packet_offset) {
    if (!recording()) return;
    const size_t payload_bytes = size_t(payload_words) * sizeof(u32);
    constexpr size_t kRecordHeaderBytes = 5 * sizeof(u32);
    if (reader.GetReadCount() < payload_bytes ||
        kRecordHeaderBytes + payload_bytes > kPacketBytes - bytes_.size()) {
      truncated_ = true;
      return;
    }
    Append(static_cast<u32>(stream));
    Append(stream_address);
    Append(packet_offset);
    Append(packet);
    Append(payload_words);
    if (payload_bytes) {
      auto range = reader.BeginRead(payload_bytes);
      bytes_.insert(bytes_.end(), range.first, range.first + range.first_length);
      if (range.second_length) {
        bytes_.insert(bytes_.end(), range.second, range.second + range.second_length);
      }
    }
  }

  bool Write() const {
    if (!started()) return false;
    std::ofstream output(path_, std::ios::binary | std::ios::trunc);
    output.write("RXPM4V1\0", 8);
    WriteWord(output, u32(first_swap_));
    WriteWord(output, u32(first_swap_ >> 32));
    WriteWord(output, frames_);
    WriteWord(output, frame_count_);
    WriteWord(output, truncated_ ? 1u : 0u);
    WriteWord(output, u32(registers_.size()));
    WriteWord(output, u32(bytes_.size()));
    WriteWord(output, u32(bin_select_));
    WriteWord(output, u32(bin_select_ >> 32));
    WriteWord(output, u32(bin_mask_));
    WriteWord(output, u32(bin_mask_ >> 32));
    for (u32 value : registers_) WriteWord(output, value);
    if (!bytes_.empty()) {
      output.write(reinterpret_cast<const char*>(bytes_.data()), bytes_.size());
    }
    output.close();
    return bool(output);
  }

 private:
  bool MatchesPhase() const {
    using rex::diagnostics::compile_trace::CurrentPhase;
    using rex::diagnostics::compile_trace::Phase;
    switch (CurrentPhase()) {
      case Phase::kBoot:
      case Phase::kPreA:
      case Phase::kPostALoading: return phase_ == "any" || phase_ == "boot";
      case Phase::kMenu: return phase_ == "any" || phase_ == "menu";
      case Phase::kActiveSong: return phase_ == "any" || phase_ == "active_song";
      case Phase::kPaused: return phase_ == "any" || phase_ == "paused";
      default: return phase_ == "any";
    }
  }

  static std::array<u8, 4> Word(u32 value) {
    return {u8(value), u8(value >> 8), u8(value >> 16), u8(value >> 24)};
  }

  static void WriteWord(std::ofstream& output, u32 value) {
    const auto word = Word(value);
    output.write(reinterpret_cast<const char*>(word.data()), word.size());
  }

  void Append(u32 value) {
    const auto word = Word(value);
    bytes_.insert(bytes_.end(), word.begin(), word.end());
  }

  std::filesystem::path path_;
  std::string phase_;
  u32 skip_swaps_;
  u32 frame_count_;
  u32 frames_ = 0;
  bool truncated_ = false;
  u64 first_swap_ = 0;
  u64 bin_select_ = 0;
  u64 bin_mask_ = 0;
  std::array<u32, xenos::RegisterFile::kRegisterCount> registers_;
  std::vector<u8> bytes_;
};

}  // namespace rex::gpu
