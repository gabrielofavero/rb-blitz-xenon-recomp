// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <optional>

namespace rb_blitz::gpu_ring_wait {

inline constexpr uint32_t kRingWaitReturnAddress = 0x8251E428;

void ConfigureEventWaits();

// The title's GPU event packets convert the shared allocation's guest virtual
// address to a physical alias and tag its bottom two bits with endianness.
inline std::optional<uint32_t> EventWritePhysicalAddress(uint32_t guest_address) {
  if (guest_address < 0xA0000000u || (guest_address & 3u)) {
    return std::nullopt;
  }
  const auto address = (guest_address & 0x1FFFFFFFu) +
                       (((guest_address >> 20) + 512u) & 0x1000u);
  if (address > 0x1FFFFFFCu) {
    return std::nullopt;
  }
  return address;
}

// Let short waits finish without blocking. Pace only consecutive polls of the
// same cursor, and give a new cursor or new wait its own immediate attempts.
class PollBackoff {
 public:
  bool ShouldPause(uint32_t wait, uint32_t cursor_address, uint32_t cursor) {
    if (wait != wait_ || cursor_address != cursor_address_ || cursor != cursor_) {
      wait_ = wait;
      cursor_address_ = cursor_address;
      cursor_ = cursor;
      repeats_ = 0;
      return false;
    }
    if (repeats_ == kImmediateRepeats) {
      return true;
    }
    ++repeats_;
    return false;
  }

  void Reset() { *this = {}; }

 private:
  static constexpr unsigned kImmediateRepeats = 3;
  uint32_t wait_ = 0;
  uint32_t cursor_address_ = 0;
  uint32_t cursor_ = 0;
  unsigned repeats_ = 0;
};

}  // namespace rb_blitz::gpu_ring_wait
