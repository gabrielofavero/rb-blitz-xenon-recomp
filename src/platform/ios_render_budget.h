// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <optional>
#include "settings/mobile_render_budget.h"

namespace rb_blitz::platform {
struct IOSMetalMemoryUsage {
  uint64_t allocated_bytes;
  uint64_t recommended_working_set_bytes;
};
std::optional<IOSMetalMemoryUsage> ReadIOSMetalMemory();

// Sample live iOS/Metal limits. Throughput calibration is only run at startup.
settings::MobileRenderBudget IOSRenderBudget(bool measure_throughput);
}
