// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <dxgi.h>

namespace rex::gpu::d3d12::detail {

// A non-failing DXGI status may still mean no image reached the display. Keep
// mode transitions out of the successful-presentation acknowledgement count.
template <typename PaintResult>
constexpr PaintResult ClassifyPresentResult(HRESULT result) {
  switch (result) {
    case DXGI_STATUS_MODE_CHANGED: return PaintResult::kNotPresentedConnectionOutdated;
    case DXGI_STATUS_MODE_CHANGE_IN_PROGRESS: return PaintResult::kNotPresented;
    case DXGI_ERROR_DEVICE_REMOVED: return PaintResult::kGPULostExternally;
    case DXGI_ERROR_DEVICE_RESET: return PaintResult::kGPULostResponsible;
    default: return SUCCEEDED(result) ? PaintResult::kPresented : PaintResult::kNotPresented;
  }
}

}  // namespace rex::gpu::d3d12::detail
