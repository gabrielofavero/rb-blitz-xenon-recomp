// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

namespace rex::gpu::vulkan {

// Maps logical scaled-resolve addresses to compact buffers. Descriptors remain
// relative to their requested logical start, so shader addressing is unchanged.
// Allocation owns hardware/budget checks. Copy and retire must not throw; retired
// handles must remain alive until all submissions using their descriptors finish.
class ScaledResolveSegments {
 public:
  static constexpr std::uint64_t kAlignment = std::uint64_t(64) << 10;

  struct Span {
    std::uint64_t start = 0;
    std::uint64_t size = 0;
    std::uint64_t handle = 0;
    std::uint64_t offset = 0;
  };

  struct Binding {
    std::uint64_t handle = 0;
    std::uint64_t offset = 0;
    std::uint64_t length = 0;
  };

  enum class Allocation { kMergeOverlaps, kRequestedRange };

  explicit ScaledResolveSegments(std::uint64_t logical_size = 0)
      : logical_size_(logical_size) {}

  bool Configure(std::uint64_t logical_size) {
    if (!spans_.empty()) return false;
    logical_size_ = logical_size;
    return true;
  }

  const std::vector<Span>& spans() const { return spans_; }

  // A range can already be backed across several resources without being
  // bindable through a single descriptor.
  bool IsRangeCovered(std::uint64_t start, std::uint64_t length) const {
    if (!ValidRange(start, length)) return false;
    const auto end = start + length;
    for (const auto& span : spans_) {
      if (start == end || span.start > start) break;
      start = std::clamp(span.start + span.size, start, end);
    }
    return start == end;
  }

  bool Find(std::uint64_t start, std::uint64_t length, Binding& binding) const {
    if (!ValidRange(start, length)) return false;
    if (!length) {
      binding = {};
      return true;
    }
    for (const auto& span : spans_) {
      if (span.start > start) break;
      if (start - span.start < span.size &&
          length <= span.size - (start - span.start)) {
        binding = {span.handle, span.offset + start - span.start, length};
        return true;
      }
    }
    return false;
  }

  // Allocate(size) returns a new nonzero handle or zero on failure.
  // Copy(source, destination, source_offset, destination_offset, size) records a
  // GPU copy before later use of the returned binding. Retirement is deferred by
  // the caller. Failure leaves existing mappings and the output binding intact.
  // kRequestedRange keeps overlapping spans' outer portions on their original
  // allocations, so a small request can fit even when a merged buffer cannot.
  template <typename Allocate, typename Copy, typename Retire>
  bool Acquire(std::uint64_t start, std::uint64_t length, Allocate&& allocate,
               Copy&& copy, Retire&& retire, Binding& binding,
               Allocation allocation = Allocation::kMergeOverlaps) {
    if (!ValidRange(start, length)) return false;
    // A contained request needs no replacement. Consequently a compact allocation
    // can trim either end of any overlapping span, leaving at most one slice per handle.
    if (Find(start, length, binding)) return true;

    std::uint64_t begin = start & ~(kAlignment - 1);
    std::uint64_t end = start + length;
    if (end & (kAlignment - 1)) {
      end += std::min(kAlignment - (end & (kAlignment - 1)), logical_size_ - end);
    }

    std::size_t first = 0;
    while (first < spans_.size() && spans_[first].start + spans_[first].size <= begin) {
      ++first;
    }
    std::size_t last = first;
    while (last < spans_.size() && spans_[last].start < end) {
      if (allocation == Allocation::kMergeOverlaps) {
        begin = std::min(begin, spans_[last].start);
        end = std::max(end, spans_[last].start + spans_[last].size);
      }
      ++last;
    }

    // Prepare all metadata before allocation or recording migration commands.
    // Publishing the resulting map is then a nonthrowing swap.
    std::vector<Span> replacement;
    const bool keep_prefix = first < last && spans_[first].start < begin;
    const bool keep_suffix = first < last && spans_[last - 1].start + spans_[last - 1].size > end;
    const std::size_t new_span = first + keep_prefix;
    try {
      replacement.reserve(spans_.size() - (last - first) + 1 + keep_prefix + keep_suffix);
      replacement.insert(replacement.end(), spans_.begin(), spans_.begin() + first);
      if (keep_prefix) {
        auto prefix = spans_[first];
        prefix.size = begin - prefix.start;
        replacement.push_back(prefix);
      }
      replacement.push_back({begin, end - begin, 0});
      if (keep_suffix) {
        auto suffix = spans_[last - 1];
        const auto skipped = end - suffix.start;
        suffix.start = end;
        suffix.size -= skipped;
        suffix.offset += skipped;
        replacement.push_back(suffix);
      }
      replacement.insert(replacement.end(), spans_.begin() + last, spans_.end());
    } catch (const std::bad_alloc&) {
      return false;
    }

    std::uint64_t handle;
    try {
      handle = allocate(end - begin);
    } catch (const std::bad_alloc&) {
      return false;
    }
    if (!handle) return false;
    replacement[new_span].handle = handle;
    for (std::size_t index = first; index < last; ++index) {
      const auto& old = spans_[index];
      const auto copy_start = std::max(old.start, begin);
      const auto copy_end = std::min(old.start + old.size, end);
      copy(old.handle, handle, old.offset + copy_start - old.start,
           copy_start - begin, copy_end - copy_start);
    }
    spans_.swap(replacement);
    for (std::size_t index = first; index < last; ++index) {
      const auto& old = replacement[index];
      if (old.start >= begin && old.start + old.size <= end) retire(old.handle);
    }
    binding = {handle, start - begin, length};
    return true;
  }

  template <typename Retire>
  void Clear(Retire&& retire) {
    for (const auto& span : spans_) retire(span.handle);
    spans_.clear();
  }

  template <typename CanDiscard, typename Retire>
  void DiscardIf(CanDiscard&& can_discard, Retire&& retire) {
    std::erase_if(spans_, [&](const Span& span) {
      if (!can_discard(span)) return false;
      retire(span.handle);
      return true;
    });
  }

 private:
  bool ValidRange(std::uint64_t start, std::uint64_t length) const {
    return start <= logical_size_ && length <= logical_size_ - start;
  }

  std::uint64_t logical_size_ = 0;
  std::vector<Span> spans_;
};

}  // namespace rex::gpu::vulkan
