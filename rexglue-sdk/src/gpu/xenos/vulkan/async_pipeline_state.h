// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace rex::gpu::vulkan::detail {

enum class MissingPipelineAction { kPending, kQueue, kCreate };

// A setting change cannot cancel a driver call or enqueue its target twice.
constexpr MissingPipelineAction GetMissingPipelineAction(bool pending, bool async_enabled,
                                                         bool null_placeholder) {
  if (pending) return MissingPipelineAction::kPending;
  return async_enabled && null_placeholder ? MissingPipelineAction::kQueue
                                          : MissingPipelineAction::kCreate;
}

constexpr bool ShouldSkipPendingPipeline(bool pending, bool async_enabled, bool missing) {
  return pending && (async_enabled || missing);
}

// Optional work is counted across the queue and running workers, but never in
// a submission's required completion gate.
constexpr bool HasRequiredPipelineCreation(std::size_t queued, std::size_t running,
                                           std::size_t optional_pending) {
  return queued + running > optional_pending;
}

// The audio gauge is a steady-clock microsecond timestamp, with zero unset.
// Never treat a future timestamp as pressure and never extend the cooldown.
constexpr bool HasRecentAudioQueuePressure(int64_t mark_us, int64_t now_us) {
  return mark_us > 0 && mark_us <= now_us && now_us - mark_us < 100'000;
}

struct PipelineCreationPriority {
  uint8_t priority = 0;
  bool optional = false;
  bool warmup = false;
  uint32_t warmup_order = 0;
};

constexpr bool IsLowerPipelineCreationPriority(PipelineCreationPriority a,
                                               PipelineCreationPriority b) {
  if (a.optional != b.optional) return a.optional;
  if (a.warmup != b.warmup) return a.warmup;
  if (a.warmup) return a.warmup_order > b.warmup_order;
  return a.priority < b.priority;
}

// Failure retires the pending marker after publishing the missing handle. The
// demand path can then retry, while an existing placeholder remains usable.
template <typename Pipeline>
void FailAsyncPipelineCreation(Pipeline& target) {
  target.real_pipeline_failed.store(true, std::memory_order_release);
  const bool placeholder = target.is_placeholder.load(std::memory_order_acquire);
  const auto handle = target.pipeline.load(std::memory_order_acquire);
  if (!placeholder || handle == decltype(handle){})
    target.pipeline.store(decltype(handle){}, std::memory_order_release);
  target.is_placeholder.store(false, std::memory_order_release);
}

}  // namespace rex::gpu::vulkan::detail
