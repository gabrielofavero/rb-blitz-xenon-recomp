/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

#include <rex/assert.h>
#include <rex/bit.h>
#include <rex/diagnostics/compile_trace.h>
#include <rex/platform/perf.h>
#include <rex/logging/log_category.h>
#include "gpu/xenos/physical_memory.h"
#include "gpu/xenos/shared_memory.h"
#include "gpu/xenos/shared_memory_snapshot_cache.h"
#include "gpu/xenos/shared_memory_write_watch_bounds.h"
#include <rex/math.h>
#include <rex/memory.h>

namespace rex::gpu {

SharedMemory::SharedMemory(IPhysicalMemory& memory, IPhysicalWriteWatch& watch)
    : physical_memory_(memory), write_watch_(watch) {
  page_size_log2_ = rex::log2_ceil(static_cast<u32>(rex::memory::GetPageSize()));
}

SharedMemory::~SharedMemory() {
  log::NoThrow(log::gpu, [this] { ShutdownCommon(); });
}

void SharedMemory::InitializeCommon(bool fine_cpu_write_watches) {
  cpu_write_watch_group_pages_ = fine_cpu_write_watches ? 8 : 64;
#if REX_PLATFORM_ANDROID
  report_cpu_write_watches_ = rex::diagnostics::compile_trace::Enabled();
  cpu_write_watch_callbacks_ = 0;
  cpu_write_watch_requested_pages_ = 0;
  cpu_write_watch_invalidated_span_pages_ = 0;
#endif
  num_system_page_flags_ = ((kBufferSize >> page_size_log2_) + 63) / 64;
  system_page_flags_valid_.assign(num_system_page_flags_, 0);
  system_page_flags_valid_and_gpu_written_.assign(num_system_page_flags_, 0);
  system_page_flags_scaled_resolved_.assign(num_system_page_flags_, 0);

  write_listener_ = write_watch_.AddWriteListener(*this);
  write_listener_registered_ = true;
}

void SharedMemory::InitializeUploadSnapshots(i32 budget_mib, bool report_uncached_uploads) {
  if (budget_mib > 0) {
    try {
      snapshot_cache_ = std::make_unique<SharedMemorySnapshotCache>(
          kBufferSize, u32(1) << page_size_log2_, size_t(budget_mib) << 20);
    } catch (const std::bad_alloc&) {
      REXGPU_WARN("Shared memory: snapshot budget unavailable; retaining normal uploads");
    }
  }
  report_uploads_ = rex::diagnostics::compile_trace::Enabled() &&
                    (snapshot_cache_ || report_uncached_uploads);
  if (report_uploads_) {
    upload_stats_time_us_ = rex::diagnostics::compile_trace::Now();
  }
}

void SharedMemory::ReportUploadSnapshots(const char* backend) {
  if (!report_uploads_) {
    return;
  }
  const u64 now = rex::diagnostics::compile_trace::Now();
  if (now - upload_stats_time_us_ >= 10'000'000) {
    REXGPU_INFO("shared_memory_snapshots: backend={} reused_pages={} uploaded_pages={} "
                "capacity_bytes={}",
                backend, snapshot_hits_, uploaded_pages_,
                snapshot_cache_ ? snapshot_cache_->capacity_bytes() : 0);
#if REX_PLATFORM_ANDROID
    if (report_cpu_write_watches_) {
      u64 callbacks, requested_pages, invalidated_span_pages;
      {
        auto lock = AcquireLock();
        callbacks = cpu_write_watch_callbacks_;
        requested_pages = cpu_write_watch_requested_pages_;
        invalidated_span_pages = cpu_write_watch_invalidated_span_pages_;
      }
      REXGPU_INFO("shared_memory_write_watches: backend={} group_pages={} callbacks={} "
                  "requested_pages={} invalidated_span_pages={}",
                  backend, cpu_write_watch_group_pages_, callbacks, requested_pages,
                  invalidated_span_pages);
    }
#endif
    upload_stats_time_us_ = now;
  }
}

void SharedMemory::InitializeSparseHostGPUMemory(u32 granularity_log2) {
  REX_ASSERT(granularity_log2 <= kBufferSizeLog2);
  REX_ASSERT(host_gpu_memory_sparse_granularity_log2_ == UINT32_MAX);
  host_gpu_memory_sparse_granularity_log2_ = granularity_log2;
  host_gpu_memory_sparse_allocated_.resize(
      static_cast<size_t>(1) << (std::max(kBufferSizeLog2 - granularity_log2, static_cast<u32>(6)) -
                                 6));
}

void SharedMemory::ShutdownCommon() {
  FireWatches(0, (kBufferSize - 1) >> page_size_log2_, false);
  REX_ASSERT(global_watches_.empty());
  snapshot_cache_.reset();
  snapshot_upload_ranges_.clear();
  snapshot_hits_ = 0;
  uploaded_pages_ = 0;
  report_uploads_ = false;
  // No watches remain, so guest threads cannot reach the pools without the lock.
  watch_node_first_free_ = nullptr;
  watch_node_current_pool_allocated_ = 0;
  watch_node_pools_.clear();
  watch_range_first_free_ = nullptr;
  watch_range_current_pool_allocated_ = 0;
  watch_range_pools_.clear();

  if (write_listener_registered_) {
    write_listener_ = ScopeGuard();
    write_listener_registered_ = false;
  }

  if (host_gpu_memory_sparse_used_bytes_) {
    host_gpu_memory_sparse_used_bytes_ = 0;
    REX_PROFILE_PLOT("gpu/shared_memory/host_gpu_memory_sparse_used_mb", 0);
  }
  if (host_gpu_memory_sparse_allocations_) {
    host_gpu_memory_sparse_allocations_ = 0;
    REX_PROFILE_PLOT("gpu/shared_memory/host_gpu_memory_sparse_allocations", 0);
  }
  host_gpu_memory_sparse_allocated_.clear();
  host_gpu_memory_sparse_allocated_.shrink_to_fit();
  host_gpu_memory_sparse_granularity_log2_ = UINT32_MAX;

  system_page_flags_valid_.clear();
  system_page_flags_valid_.shrink_to_fit();
  system_page_flags_valid_and_gpu_written_.clear();
  system_page_flags_valid_and_gpu_written_.shrink_to_fit();
  system_page_flags_scaled_resolved_.clear();
  system_page_flags_scaled_resolved_.shrink_to_fit();
  num_system_page_flags_ = 0;
}

void SharedMemory::InvalidateAllPages() {
  auto lock = AcquireLock();
  if (snapshot_cache_) {
    snapshot_cache_->Clear();
  }

  std::fill(system_page_flags_valid_.begin(), system_page_flags_valid_.end(), static_cast<u64>(0));
  std::fill(system_page_flags_valid_and_gpu_written_.begin(),
            system_page_flags_valid_and_gpu_written_.end(), static_cast<u64>(0));
}

void SharedMemory::SetSystemPageFlagsValidWithGPUDataWritten() {
  auto lock = AcquireLock();

  system_page_flags_valid_ = system_page_flags_valid_and_gpu_written_;
}

void SharedMemory::ClearCache() {
  // GPU written data is kept, so the watches fire as GPU invalidations.
  FireWatches(0, (kBufferSize - 1) >> page_size_log2_, true);
  // No watches remain, so guest threads cannot reach the pools without the lock.
  watch_node_first_free_ = nullptr;
  watch_node_current_pool_allocated_ = 0;
  watch_node_pools_.clear();
  watch_range_first_free_ = nullptr;
  watch_range_current_pool_allocated_ = 0;
  watch_range_pools_.clear();
  SetSystemPageFlagsValidWithGPUDataWritten();
}

SharedMemory::GlobalWatchHandle SharedMemory::RegisterGlobalWatch(GlobalWatchCallback callback,
                                                                  void* callback_context) {
  auto watch = std::make_unique<GlobalWatch>();
  watch->callback = callback;
  watch->callback_context = callback_context;
  GlobalWatch* raw = watch.get();

  auto lock = AcquireLock();
  global_watches_.push_back(std::move(watch));

  return reinterpret_cast<GlobalWatchHandle>(raw);
}

void SharedMemory::UnregisterGlobalWatch(GlobalWatchHandle handle) {
  auto watch = reinterpret_cast<GlobalWatch*>(handle);
  std::unique_ptr<GlobalWatch> removed;
  {
    auto lock = AcquireLock();
    auto it = std::find_if(
        global_watches_.begin(), global_watches_.end(),
        [watch](const std::unique_ptr<GlobalWatch>& entry) { return entry.get() == watch; });
    REX_ASSERT(!(it == global_watches_.end()));
    if (it != global_watches_.end()) {
      removed = std::move(*it);
      global_watches_.erase(it);
    }
  }
}

SharedMemory::WatchHandle SharedMemory::WatchMemoryRange(const ScopeGuard&, u32 start, u32 length,
                                                         WatchCallback callback,
                                                         void* callback_context,
                                                         void* callback_data,
                                                         u64 callback_argument) {
  if (length == 0 || start >= kBufferSize) {
    return nullptr;
  }
  length = std::min(length, kBufferSize - start);
  u32 watch_page_first = start >> page_size_log2_;
  u32 watch_page_last = (start + length - 1) >> page_size_log2_;
  u32 bucket_first = watch_page_first << page_size_log2_ >> kWatchBucketSizeLog2;
  u32 bucket_last = watch_page_last << page_size_log2_ >> kWatchBucketSizeLog2;

  WatchRange* range = watch_range_first_free_;
  if (range != nullptr) {
    watch_range_first_free_ = range->next_free;
  } else {
    if (watch_range_pools_.empty() || watch_range_current_pool_allocated_ >= kWatchRangePoolSize) {
      watch_range_pools_.push_back(
          std::make_unique_for_overwrite<WatchRange[]>(kWatchRangePoolSize));
      watch_range_current_pool_allocated_ = 0;
    }
    range = &(watch_range_pools_.back()[watch_range_current_pool_allocated_++]);
  }
  range->callback = callback;
  range->callback_context = callback_context;
  range->callback_data = callback_data;
  range->callback_argument = callback_argument;
  range->page_first = watch_page_first;
  range->page_last = watch_page_last;

  WatchNode* node_previous = nullptr;
  for (u32 i = bucket_first; i <= bucket_last; ++i) {
    WatchNode* node = watch_node_first_free_;
    if (node != nullptr) {
      watch_node_first_free_ = node->next_free;
    } else {
      if (watch_node_pools_.empty() || watch_node_current_pool_allocated_ >= kWatchNodePoolSize) {
        watch_node_pools_.push_back(
            std::make_unique_for_overwrite<WatchNode[]>(kWatchNodePoolSize));
        watch_node_current_pool_allocated_ = 0;
      }
      node = &(watch_node_pools_.back()[watch_node_current_pool_allocated_++]);
    }
    node->range = range;
    node->range_node_next = nullptr;
    if (node_previous != nullptr) {
      node_previous->range_node_next = node;
    } else {
      range->node_first = node;
    }
    node_previous = node;
    node->bucket_node_previous = nullptr;
    node->bucket_node_next = watch_buckets_[i];
    if (watch_buckets_[i] != nullptr) {
      watch_buckets_[i]->bucket_node_previous = node;
    }
    watch_buckets_[i] = node;
  }

  return reinterpret_cast<WatchHandle>(range);
}

void SharedMemory::UnwatchMemoryRange(WatchHandle handle) {
  auto lock = AcquireLock();
  UnwatchMemoryRange(lock, handle);
}

void SharedMemory::UnwatchMemoryRange(const ScopeGuard&, WatchHandle handle) {
  UnlinkWatchRange(reinterpret_cast<WatchRange*>(handle));
}

void SharedMemory::FireWatches(u32 page_first, u32 page_last, bool invalidated_by_gpu) {
  auto lock = AcquireLock();
  FireWatchesLocked(page_first, page_last, invalidated_by_gpu);
}

void SharedMemory::FireWatchesLocked(u32 page_first, u32 page_last, bool invalidated_by_gpu,
                                     const WatchRange* refreshed_range) {
  u32 address_first = page_first << page_size_log2_;
  u32 address_last = (page_last << page_size_log2_) + ((1 << page_size_log2_) - 1);
  u32 bucket_first = address_first >> kWatchBucketSizeLog2;
  u32 bucket_last = address_last >> kWatchBucketSizeLog2;

  // CPU writes are compared on the next refresh. GPU writes replace the mirror.
  if (invalidated_by_gpu && snapshot_cache_) {
    snapshot_cache_->Invalidate(address_first, address_last);
  }
  for (const auto& global_watch : global_watches_) {
    global_watch->callback(global_watch->callback_context, address_first, address_last,
                           invalidated_by_gpu);
  }

  for (u32 i = bucket_first; i <= bucket_last; ++i) {
    WatchNode* node = watch_buckets_[i];
    while (node != nullptr) {
      WatchRange* range = node->range;
      // Fetch the next node first, since the callback breaks the links.
      node = node->bucket_node_next;
      if (range != refreshed_range && page_first <= range->page_last &&
          page_last >= range->page_first) {
        range->callback(range->callback_context, range->callback_data, range->callback_argument,
                        invalidated_by_gpu);
        UnlinkWatchRange(range);
      }
    }
  }
}

void SharedMemory::RangeWrittenByGPU(u32 start, u32 length) {
  RangeWrittenByGPU(start, length, nullptr);
}

void SharedMemory::RangeWrittenByGPU(u32 start, u32 length, const WatchHandle* refreshed_watch,
                                     GpuWriteTarget target) {
  if (length == 0 || start >= kBufferSize) {
    return;
  }
  length = std::min(length, kBufferSize - start);
  u32 end = start + length - 1;
  u32 page_first = start >> page_size_log2_;
  u32 page_last = end >> page_size_log2_;

  {
    auto lock = AcquireLock();
    const auto* refreshed_range =
        refreshed_watch ? reinterpret_cast<const WatchRange*>(*refreshed_watch) : nullptr;
    if (refreshed_range && (refreshed_range->page_first < page_first ||
                            refreshed_range->page_last > page_last)) {
      refreshed_range = nullptr;
    }
    FireWatchesLocked(page_first, page_last, true, refreshed_range);
  }

  MarkPagesWritten(start, length, target == GpuWriteTarget::kScaledResolve
                                      ? PageWrite::kGpuScaledResolve
                                      : PageWrite::kGpuSharedMemory);
}

bool SharedMemory::AllocateSparseHostGPUMemoryRange([[maybe_unused]] u32 offset_allocations,
                                                    [[maybe_unused]] u32 length_allocations) {
  REX_ASSERT_ALWAYS(
      "Sparse host GPU memory allocation has been initialized, but the "
      "implementation doesn't provide AllocateSparseHostGPUMemoryRange");
  return false;
}

void SharedMemory::MarkRangeValid(u32 start, u32 length, bool written_by_gpu) {
  MarkPagesWritten(start, length, written_by_gpu ? PageWrite::kGpuSharedMemory
                                                 : PageWrite::kCpuUpload);
}

void SharedMemory::MarkPagesWritten(u32 start, u32 length, PageWrite write) {
  if (length == 0 || start >= kBufferSize) {
    return;
  }
  length = std::min(length, kBufferSize - start);
  u32 last = start + length - 1;
  u32 valid_page_first = start >> page_size_log2_;
  u32 valid_page_last = last >> page_size_log2_;
  u32 valid_block_first = valid_page_first >> 6;
  u32 valid_block_last = valid_page_last >> 6;

  {
    auto lock = AcquireLock();

    for (u32 i = valid_block_first; i <= valid_block_last; ++i) {
      u64 valid_bits = UINT64_MAX;
      if (i == valid_block_first) {
        valid_bits &= ~((static_cast<u64>(1) << (valid_page_first & 63)) - 1);
      }
      if (i == valid_block_last && (valid_page_last & 63) != 63) {
        valid_bits &= (static_cast<u64>(1) << ((valid_page_last & 63) + 1)) - 1;
      }
      if (write == PageWrite::kGpuScaledResolve) {
        // A scaled resolve updates separate storage. Other guest allocations in
        // this page still need the normal shared-memory upload and frame refresh.
        system_page_flags_scaled_resolved_[i] |= valid_bits;
      } else {
        system_page_flags_valid_[i] |= valid_bits;
        u64& gpu_written = system_page_flags_valid_and_gpu_written_[i];
        gpu_written = write == PageWrite::kGpuSharedMemory ? gpu_written | valid_bits
                                                          : gpu_written & ~valid_bits;
      }
    }
  }

  if (write_listener_registered_) {
    write_watch_.WatchPhysicalWrites({valid_page_first << page_size_log2_,
                                      (valid_page_last - valid_page_first + 1) << page_size_log2_});
  }
}

void SharedMemory::UnlinkWatchRange(WatchRange* range) {
  u32 bucket = range->page_first << page_size_log2_ >> kWatchBucketSizeLog2;
  WatchNode* node = range->node_first;
  while (node != nullptr) {
    WatchNode* node_next = node->range_node_next;
    if (node->bucket_node_previous != nullptr) {
      node->bucket_node_previous->bucket_node_next = node->bucket_node_next;
    } else {
      watch_buckets_[bucket] = node->bucket_node_next;
    }
    if (node->bucket_node_next != nullptr) {
      node->bucket_node_next->bucket_node_previous = node->bucket_node_previous;
    }
    node->next_free = watch_node_first_free_;
    watch_node_first_free_ = node;
    node = node_next;
    ++bucket;
  }
  range->next_free = watch_range_first_free_;
  watch_range_first_free_ = range;
}

bool SharedMemory::FilterSnapshotHits() {
  const u32 page_size = u32(1) << page_size_log2_;
  snapshot_upload_ranges_.clear();
  for (const auto& [first_page, page_count] : upload_ranges_) {
    const u32 address = first_page << page_size_log2_;
    const u32 length = page_count << page_size_log2_;
    // Arm the guest write watch before reading any bytes.
    MarkRangeValid(address, length, false);
    const u8* source = GetPhysicalForRead(physical_memory_, address, length);
    if (!source) {
      return false;
    }
    for (u32 offset = 0; offset < page_count; ++offset) {
      const u32 page = first_page + offset;
      if (snapshot_cache_->Matches(page, source + size_t(offset) * page_size)) {
        ++snapshot_hits_;
        continue;
      }
      if (!snapshot_upload_ranges_.empty() &&
          snapshot_upload_ranges_.back().first + snapshot_upload_ranges_.back().second == page) {
        ++snapshot_upload_ranges_.back().second;
      } else {
        snapshot_upload_ranges_.emplace_back(page, 1);
      }
    }
  }
  return true;
}

bool SharedMemory::StageUpload(u32 address, u32 length, u8* mapping) {
  const u8* source = GetPhysicalForRead(physical_memory_, address, length);
  if (!source) {
    return false;
  }
  if (snapshot_cache_) {
    const u32 page_size = u32(1) << page_size_log2_;
    for (u32 offset = 0; offset < length; offset += page_size) {
      // Stage the private snapshot bytes, since the guest may write while copies are queued.
      const u8* snapshot =
          snapshot_cache_->RememberUpload((address + offset) >> page_size_log2_, source + offset);
      std::memcpy(mapping + offset, snapshot, page_size);
    }
  } else {
    MarkRangeValid(address, length, false);
    std::memcpy(mapping, source, length);
  }
  if (report_uploads_) {
    uploaded_pages_ += length >> page_size_log2_;
  }
  return true;
}

bool SharedMemory::RequestRanges(const std::pair<u32, u32>* ranges, size_t count) {
  if (ranges == nullptr || !count) {
    return true;
  }

  const std::pair<u32, u32>* merged_ranges = ranges;
  size_t merged_range_count = count;
  if (count == 1) {
    // Single-range requests need no allocation, sorting or page union.
    const auto [start, length] = ranges[0];
    if (!length) {
      return true;
    }
    if (start > kBufferSize || kBufferSize - start < length) {
      return false;
    }
  } else {
    // The mirror/upload operates on whole system pages. Merge from the start
    // at page granularity so disjoint byte ranges on one page upload it once.
    const u32 page_mask = (u32(1) << page_size_log2_) - 1;
    merged_request_ranges_.clear();
    merged_request_ranges_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      const auto [start, length] = ranges[i];
      if (!length) {
        continue;
      }
      if (start > kBufferSize || kBufferSize - start < length) {
        return false;
      }
      const u32 first_byte = start & ~page_mask;
      const u32 end_byte = (start + length + page_mask) & ~page_mask;
      merged_request_ranges_.emplace_back(first_byte, end_byte - first_byte);
    }
    if (merged_request_ranges_.empty()) {
      return true;
    }

    std::sort(merged_request_ranges_.begin(), merged_request_ranges_.end());
    size_t write = 0;
    for (size_t i = 1; i < merged_request_ranges_.size(); ++i) {
      auto& previous = merged_request_ranges_[write];
      const auto& current = merged_request_ranges_[i];
      const u32 previous_end = previous.first + previous.second;
      if (current.first > previous_end) {
        merged_request_ranges_[++write] = current;
      } else {
        previous.second = std::max(previous_end, current.first + current.second) - previous.first;
      }
    }
    merged_ranges = merged_request_ranges_.data();
    merged_range_count = write + 1;
  }

  REX_PROFILE_SCOPE("gpu");

  for (size_t i = 0; i < merged_range_count; ++i) {
    if (!AllocateHostGPUMemory(merged_ranges[i].first, merged_ranges[i].second)) {
      return false;
    }
  }

  upload_ranges_.clear();
  auto append_upload_range = [this](u32 page_start, u32 page_count) {
    if (!page_count) {
      return;
    }
    if (!upload_ranges_.empty()) {
      std::pair<u32, u32>& last_upload_range = upload_ranges_.back();
      if (last_upload_range.first + last_upload_range.second == page_start) {
        last_upload_range.second += page_count;
        return;
      }
    }
    upload_ranges_.emplace_back(page_start, page_count);
  };
  {
    auto lock = AcquireLock();
    for (size_t range_index = 0; range_index < merged_range_count; ++range_index) {
      const auto& range = merged_ranges[range_index];
      u32 page_first = range.first >> page_size_log2_;
      u32 page_last = (range.first + range.second - 1) >> page_size_log2_;
      u32 block_first = page_first >> 6;
      u32 block_last = page_last >> 6;
      u32 range_start = UINT32_MAX;
      for (u32 i = block_first; i <= block_last; ++i) {
        u64 block_valid = system_page_flags_valid_[i];
        if (i == block_first) {
          u64 block_before = (static_cast<u64>(1) << (page_first & 63)) - 1;
          block_valid |= block_before;
        }
        if (i == block_last && (page_last & 63) != 63) {
          u64 block_inside = (static_cast<u64>(1) << ((page_last & 63) + 1)) - 1;
          block_valid |= ~block_inside;
        }

        while (true) {
          u32 block_page;
          if (range_start == UINT32_MAX) {
            if (!rex::bit_scan_forward(~block_valid, &block_page)) {
              break;
            }
            range_start = (i << 6) + block_page;
          } else {
            u64 block_valid_from_start = block_valid;
            if (i == (range_start >> 6)) {
              block_valid_from_start &= ~((static_cast<u64>(1) << (range_start & 63)) - 1);
            }
            if (!rex::bit_scan_forward(block_valid_from_start, &block_page)) {
              break;
            }
            append_upload_range(range_start, (i << 6) + block_page - range_start);
            block_valid |= (static_cast<u64>(1) << block_page) - 1;
            range_start = UINT32_MAX;
          }
        }
      }
      if (range_start != UINT32_MAX) {
        append_upload_range(range_start, page_last + 1 - range_start);
      }
    }
  }

  REX_PROFILE_PLOT("gpu/shared_memory/request_ranges_count", static_cast<u32>(count));
  REX_PROFILE_PLOT("gpu/shared_memory/request_ranges_merged_count",
                   static_cast<u32>(merged_range_count));
  REX_PROFILE_PLOT("gpu/shared_memory/request_ranges_upload_count",
                   static_cast<u32>(upload_ranges_.size()));

  if (upload_ranges_.empty()) {
    return true;
  }

  if (!snapshot_cache_) {
    return UploadRanges(upload_ranges_);
  }
  const auto rollback = [this] {
    auto lock = AcquireLock();
    for (const auto& [page, page_count] : upload_ranges_) {
      OnPhysicalWrite({page << page_size_log2_, page_count << page_size_log2_}, true);
    }
  };
  try {
    if (FilterSnapshotHits() &&
        (snapshot_upload_ranges_.empty() || UploadRanges(snapshot_upload_ranges_))) {
      return true;
    }
  } catch (...) {
    // An interrupted recording may have staged bytes without recording their copy.
    snapshot_cache_->Clear();
    rollback();
    throw;
  }
  // The normal failure path records any staged prefix before returning.
  rollback();
  return false;
}

bool SharedMemory::RequestRange(u32 start, u32 length) {
  std::pair<u32, u32> range(start, length);
  return RequestRanges(&range, 1);
}

#if REX_PLATFORM_ANDROID
SharedMemory::CpuUploadSnapshotReceipt SharedMemory::CopyCpuUploadSnapshot(
    u32 address, std::span<u8> destination) const {
  CpuUploadSnapshotReceipt receipt;
  if (destination.empty() || destination.size() > kNativeMultimeshSnapshotMaxBytes ||
      address >= kBufferSize ||
      destination.size() > kBufferSize - address) {
    return receipt;
  }
  const u32 page_size = u32(1) << page_size_log2_;
  const u32 first_page = address >> page_size_log2_;
  const u32 last_page = (address + u32(destination.size()) - 1) >> page_size_log2_;
  receipt.pages = last_page - first_page + 1;
  auto lock = AcquireLock();
  for (u32 page = first_page; page <= last_page; ++page) {
    const u64 bit = u64(1) << (page & 63);
    const u32 block = page >> 6;
    const bool valid = (system_page_flags_valid_[block] & bit) != 0;
    const bool gpu_owned = ((system_page_flags_valid_and_gpu_written_[block] |
                             system_page_flags_scaled_resolved_[block]) & bit) != 0;
    receipt.valid_pages += valid;
    receipt.gpu_owned_pages += gpu_owned;
    receipt.cpu_snapshot_pages += valid && !gpu_owned &&
                                  snapshot_cache_ && snapshot_cache_->FindPage(page);
  }
  if (receipt.gpu_owned_pages) {
    receipt.status = "gpu_owned_page";
  } else if (receipt.valid_pages != receipt.pages) {
    receipt.status = "invalid_page";
  } else if (!snapshot_cache_) {
    receipt.status = "snapshot_disabled";
  } else if (receipt.cpu_snapshot_pages != receipt.pages) {
    receipt.status = "snapshot_missing";
  } else {
    // Every touched page is resident and CPU-backed. Retained bytes are independent
    // of live guest mappings; the page flags and GPU-write invalidations are locked.
    u32 page_offset = address & (page_size - 1);
    for (u32 page = first_page; page <= last_page; ++page) {
      const size_t length = std::min<size_t>(page_size - page_offset, destination.size());
      std::memcpy(destination.data(), snapshot_cache_->FindPage(page) + page_offset, length);
      destination = destination.subspan(length);
      receipt.copied_bytes += u32(length);
      page_offset = 0;
    }
    receipt.status = "complete";
  }
  return receipt;
}
#endif

PhysicalRange SharedMemory::OnPhysicalWrite(PhysicalRange range, bool exact_range) {
  u32 physical_address_start = range.address;
  u32 length = range.length;
  if (length == 0 || physical_address_start >= kBufferSize) {
    return PhysicalRange{0, UINT32_MAX};
  }
  length = std::min(length, kBufferSize - physical_address_start);
  u32 physical_address_last = physical_address_start + (length - 1);

  u32 page_first = physical_address_start >> page_size_log2_;
  u32 page_last = physical_address_last >> page_size_log2_;
  u32 block_first = page_first >> 6;
  u32 block_last = page_last >> 6;

  if (!exact_range) {
#if REX_PLATFORM_ANDROID
    if (report_cpu_write_watches_) {
      ++cpu_write_watch_callbacks_;
      cpu_write_watch_requested_pages_ += page_last - page_first + 1;
    }
#endif
    // A smaller unwatch group leaves neighboring frequently-read resources
    // protected and valid, limiting redundant upload snapshot comparisons.
    const auto [expanded_first, expanded_last] = ExpandCpuWriteWatchBounds(
        page_first, page_last,
        system_page_flags_valid_and_gpu_written_[block_first] |
            system_page_flags_scaled_resolved_[block_first],
        system_page_flags_valid_and_gpu_written_[block_last] |
            system_page_flags_scaled_resolved_[block_last],
        cpu_write_watch_group_pages_);
    page_first = expanded_first;
    page_last = expanded_last;
#if REX_PLATFORM_ANDROID
    if (report_cpu_write_watches_) {
      cpu_write_watch_invalidated_span_pages_ += page_last - page_first + 1;
    }
#endif
  }

  for (u32 i = block_first; i <= block_last; ++i) {
    u64 invalidate_bits = UINT64_MAX;
    if (i == block_first) {
      invalidate_bits &= ~((static_cast<u64>(1) << (page_first & 63)) - 1);
    }
    if (i == block_last && (page_last & 63) != 63) {
      invalidate_bits &= (static_cast<u64>(1) << ((page_last & 63) + 1)) - 1;
    }
    system_page_flags_valid_[i] &= ~invalidate_bits;
    system_page_flags_valid_and_gpu_written_[i] &= ~invalidate_bits;
    system_page_flags_scaled_resolved_[i] &= ~invalidate_bits;
  }

  FireWatchesLocked(page_first, page_last, false);

  return PhysicalRange{page_first << page_size_log2_, (page_last - page_first + 1)
                                                          << page_size_log2_};
}

bool SharedMemory::AllocateHostGPUMemory(u32 start, u32 length) {
  if (host_gpu_memory_sparse_granularity_log2_ == UINT32_MAX) {
    return true;
  }
  if (!length) {
    return true;
  }
  if (start > kBufferSize || (kBufferSize - start) < length) {
    return false;
  }
  u32 page_first = start >> page_size_log2_;
  u32 page_last = (start + length - 1) >> page_size_log2_;
  u32 allocation_first = page_first << page_size_log2_ >> host_gpu_memory_sparse_granularity_log2_;
  u32 allocation_last = page_last << page_size_log2_ >> host_gpu_memory_sparse_granularity_log2_;
  while (true) {
    std::pair<size_t, size_t> allocation_range =
        rex::GetNextRangeUnset(host_gpu_memory_sparse_allocated_.data(), allocation_first,
                               allocation_last - allocation_first + 1);
    if (!allocation_range.second) {
      break;
    }
    if (!AllocateSparseHostGPUMemoryRange(static_cast<u32>(allocation_range.first),
                                          static_cast<u32>(allocation_range.second))) {
      return false;
    }
    rex::SetRange(host_gpu_memory_sparse_allocated_.data(), allocation_range.first,
                  allocation_range.second);
    ++host_gpu_memory_sparse_allocations_;
    REX_PROFILE_PLOT("gpu/shared_memory/host_gpu_memory_sparse_allocations",
                     host_gpu_memory_sparse_allocations_);
    host_gpu_memory_sparse_used_bytes_ += static_cast<u32>(allocation_range.second)
                                          << host_gpu_memory_sparse_granularity_log2_;
    REX_PROFILE_PLOT("gpu/shared_memory/host_gpu_memory_sparse_used_mb",
                     (host_gpu_memory_sparse_used_bytes_ + ((1 << 20) - 1)) >> 20);
    allocation_first = static_cast<u32>(allocation_range.first + allocation_range.second);
  }
  return true;
}

}  // namespace rex::gpu
