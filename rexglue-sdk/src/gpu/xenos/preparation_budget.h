// SPDX-License-Identifier: BSD-3-Clause
// Background preparation leaves CPU time for audio and the guest/UI.
#pragma once
#include <algorithm>
#include <cstddef>
namespace rex::gpu {
inline size_t PreparationWorkerCount(size_t work, size_t processors) {
  const size_t available = processors > 2 ? processors - 2 : 1;
  return std::min(work, std::min(size_t(4), available));
}
}
