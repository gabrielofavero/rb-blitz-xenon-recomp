// Copyright 2026. Released under the BSD license - see LICENSE.
#pragma once

#include <cstdint>
#include <utility>
#include <winerror.h>

namespace rex::gpu::d3d12 {

// HRESULT success is nonnegative, and S_OK is zero. Never combine HRESULTs
// with boolean && inside SUCCEEDED: that can skip arming the event yet wait.
template <typename Arm, typename Wait>
HRESULT ArmAndWaitForFence(Arm&& arm, Wait&& wait) {
  const HRESULT armed = std::forward<Arm>(arm)();
  return FAILED(armed) ? armed : std::forward<Wait>(wait)();
}

template <typename Signal, typename Arm, typename Wait>
HRESULT SignalAndWaitForFence(Signal&& signal, Arm&& arm, Wait&& wait) {
  const HRESULT signaled = std::forward<Signal>(signal)();
  return FAILED(signaled) ? signaled : ArmAndWaitForFence(
      std::forward<Arm>(arm), std::forward<Wait>(wait));
}

// Cross-queue access uses only values published after a successful Signal.
// A failed publication cannot become a GPU wait that blocks the consumer indefinitely.
template <typename Completed, typename Wait>
HRESULT EnqueueWaitForPublishedFence(uint64_t submission, Completed&& completed, Wait&& wait) {
  if (!submission) return S_OK;
  if (submission == UINT64_MAX) return E_FAIL;
  const uint64_t completed_submission = std::forward<Completed>(completed)();
  if (completed_submission == UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
  if (completed_submission >= submission) return S_OK;
  return std::forward<Wait>(wait)(submission);
}

// Allocation/mapping proves neither that data was written nor GPU completion.
// UINT64_MAX is D3D12's device-removal sentinel, not a completed submission.
inline bool ReadbackCopyReady(uint64_t written_submission, uint64_t completed_submission,
                              uint32_t written_size, uint32_t required_size) {
  return written_submission != 0 && completed_submission != UINT64_MAX &&
      written_submission <= completed_submission && required_size != 0 &&
      required_size <= written_size;
}

}  // namespace rex::gpu::d3d12
