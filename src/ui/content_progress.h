// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>

namespace rb_blitz::content_progress {

// A batch is one real XAM aggregate enumerator, including every source the SDK
// put in it. Its size is not the number of packages in the host's flat cache.
// Finishing a batch does not finish discovery: the guest may mount/parse/save
// afterwards, or start another batch. Only the usable menu ends the attempt.
enum class Phase {
  kIdle, kScanning, kIndexing, kLoadingCache, kEnumerating, kMounting,
  kFinalizing, kGraphics, kComplete, kAbandoned, kCheckingFiles
};
inline constexpr uint32_t kSuccess = 0;
inline constexpr uint32_t kNoMoreFiles = 0x80070012;
inline constexpr uint32_t kPending = 997;

struct Progress {
  Phase phase = Phase::kIdle;
  uint32_t attempt = 0;
  uint32_t batch = 0;
  uint32_t current = 0;
  uint32_t total = 0;
  uint32_t scanned = 0;
  uint32_t scan_total = 0;
  uint64_t successful = 0;
  uint64_t failures = 0;
  int percent = -1;  // No measured work yet.

  bool active() const {
    return phase != Phase::kIdle && phase != Phase::kComplete && phase != Phase::kAbandoned;
  }
};

class Model {
 public:
  const Progress& Get() const { return progress_; }
  void Begin() {
    const auto attempt = progress_.attempt + 1;
    progress_ = {};
    progress_.attempt = attempt;
    progress_.phase = Phase::kScanning;
    batches_.clear();
    next_batch_ = 0;
    mount_current_ = mount_total_ = 0;
    scan_measured_ = false;
    file_check_measured_ = false;
  }

  void LoadingCache() {
    if (progress_.phase == Phase::kScanning) progress_.phase = Phase::kLoadingCache;
  }

  void WaitingForSources(bool indexing, uint32_t scanned = 0, uint32_t total = 0) {
    if (!progress_.active()) return;
    progress_.phase = indexing ? Phase::kIndexing : Phase::kScanning;
    if (indexing) return;
    if (total) scan_measured_ = true;
    progress_.scanned = std::min(scanned, total);
    progress_.scan_total = total;
    const int start = file_check_measured_ ? 10 : 0;
    Advance(start, 25 - start, progress_.scanned, total);
  }

  void CheckingFiles(uint32_t checked, uint32_t total) {
    if (!progress_.active() || !total) return;
    progress_.phase = Phase::kCheckingFiles;
    scan_measured_ = file_check_measured_ = true;
    progress_.scanned = std::min(checked, total);
    progress_.scan_total = total;
    Advance(0, 10, checked, total);
  }

  void StartEnumeration() {
    if (!progress_.active()) return;
    progress_.phase = Phase::kEnumerating;
    if (scan_measured_) progress_.percent = std::max(progress_.percent, 25);
  }

  void Enumerated(uint32_t handle, uint32_t total, uint32_t result) {
    if (!progress_.active()) return;
    // A late completion can update diagnostics without taking the display back
    // from mounting or finalization.
    const bool displaying_enumeration = progress_.phase == Phase::kEnumerating;
    auto& batch = batches_[handle];
    if (batch.number == 0 || (batch.ended && result == kSuccess)) {
      batch = {++next_batch_, 0, total, false};
    }
    if (batch.total == 0) batch.total = total;
    progress_.batch = batch.number;
    progress_.total = batch.total;
    if (result == kNoMoreFiles) {
      batch.ended = true;
    } else if (result == kSuccess) {
      ++progress_.successful;
      ++batch.current;
    } else if (result != kPending) {
      ++progress_.failures;
    }
    progress_.current = batch.total ? std::min(batch.current, batch.total) : 0;
    if (displaying_enumeration) {
      const int start = scan_measured_ ? 25 : 0;
      Advance(start, 45 - start, ItemsCounted(), ItemsExpected());
    }
  }

  void SetMountTotal(int32_t total) {
    if (!progress_.active()) return;
    progress_.phase = total > 0 ? Phase::kMounting : Phase::kFinalizing;
    mount_total_ = total > 0 ? static_cast<uint32_t>(total) : 0;
    mount_current_ = 0;
    Advance(45, 45, mount_current_, mount_total_);
  }

  void Mounted() {
    if (progress_.phase != Phase::kMounting || mount_current_ == mount_total_) return;
    Advance(45, 45, ++mount_current_, mount_total_);
  }

  void Finalizing() {
    if (progress_.active()) progress_.phase = Phase::kFinalizing;
  }

  void Graphics(uint64_t current, uint64_t total) {
    if (!progress_.active()) return;
    progress_.phase = Phase::kGraphics;
    Advance(90, 9, current, total);
  }

  bool Abandon() {
    if (!progress_.active()) return false;
    progress_.phase = Phase::kAbandoned;
    return true;
  }

  bool MenuReady() {
    if (!progress_.active()) return false;
    progress_.phase = Phase::kComplete;
    progress_.percent = 100;
    return true;
  }

  // A batch with an unknown size contributes neither a count nor a denominator.
  uint64_t ItemsCounted() const {
    uint64_t counted = 0;
    for (const auto& entry : batches_) {
      counted += std::min(entry.second.current, entry.second.total);
    }
    return counted;
  }
  uint64_t ItemsExpected() const {
    uint64_t expected = 0;
    for (const auto& entry : batches_) {
      expected += entry.second.total;
    }
    return expected;
  }

 private:
  void Advance(int start, int span, uint64_t current, uint64_t total) {
    if (total == 0) return;
    const auto percent = start + static_cast<int>(std::min(current, total) * span / total);
    progress_.percent = std::max(progress_.percent, percent);
  }

  Progress progress_;
  struct Batch { uint32_t number = 0, current = 0, total = 0; bool ended = false; };
  std::map<uint32_t, Batch> batches_;
  uint32_t next_batch_ = 0;
  uint32_t mount_current_ = 0;
  uint32_t mount_total_ = 0;
  bool scan_measured_ = false;
  bool file_check_measured_ = false;
};

}  // namespace rb_blitz::content_progress
