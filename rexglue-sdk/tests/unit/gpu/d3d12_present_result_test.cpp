// SPDX-License-Identifier: BSD-3-Clause
#if defined(_WIN32)
#include "gpu/xenos/host/d3d12/present_result.h"
#include "rex_test.h"

namespace {
enum class Outcome {
  kPresented, kNotPresented, kNotPresentedConnectionOutdated,
  kGPULostExternally, kGPULostResponsible
};
using rex::gpu::d3d12::detail::ClassifyPresentResult;
REX_TEST_CASE("DXGI mode statuses never acknowledge a successful UI presentation",
              "[gpu][d3d12_present_result]") {
  // Both status codes satisfy SUCCEEDED, which cannot classify presentation.
  CHECK(SUCCEEDED(DXGI_STATUS_MODE_CHANGED));
  CHECK(SUCCEEDED(DXGI_STATUS_MODE_CHANGE_IN_PROGRESS));
  CHECK(ClassifyPresentResult<Outcome>(DXGI_STATUS_MODE_CHANGED) ==
        Outcome::kNotPresentedConnectionOutdated);
  CHECK(ClassifyPresentResult<Outcome>(DXGI_STATUS_MODE_CHANGE_IN_PROGRESS) ==
        Outcome::kNotPresented);
}
REX_TEST_CASE("DXGI success, ordinary failure and device loss keep their existing classification",
              "[gpu][d3d12_present_result]") {
  CHECK(ClassifyPresentResult<Outcome>(S_OK) == Outcome::kPresented);
  CHECK(ClassifyPresentResult<Outcome>(E_FAIL) == Outcome::kNotPresented);
  CHECK(ClassifyPresentResult<Outcome>(DXGI_ERROR_DEVICE_REMOVED) == Outcome::kGPULostExternally);
  CHECK(ClassifyPresentResult<Outcome>(DXGI_ERROR_DEVICE_RESET) == Outcome::kGPULostResponsible);
}
}  // namespace
#endif
