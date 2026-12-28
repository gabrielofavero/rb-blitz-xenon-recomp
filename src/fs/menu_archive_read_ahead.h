// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace rb_blitz::fs {

class MenuArchiveReadAheadWindow {
 public:
  static constexpr uint64_t kReadBytes = 64 * 1024;
  static constexpr uint64_t kWindowBytes = 8 * kReadBytes;

  // Require forward access before warming a window. A seek discards the old prediction.
  std::optional<uint64_t> Observe(uint64_t offset, uint64_t file_size) {
    if (offset > file_size || file_size - offset < kReadBytes) return {};
    const auto previous = previous_;
    previous_ = offset;
    if (!previous || offset <= *previous || offset - *previous > kWindowBytes) {
      covered_until_ = 0;
      return {};
    }

    const uint64_t consumed = offset + kReadBytes;
    const uint64_t next = std::max(consumed, covered_until_);
    if (next - consumed > kWindowBytes / 2 || next >= file_size) return {};
    covered_until_ = next + std::min(kWindowBytes, file_size - next);
    return next;
  }

 private:
  std::optional<uint64_t> previous_;
  uint64_t covered_until_ = 0;
};

}  // namespace rb_blitz::fs
