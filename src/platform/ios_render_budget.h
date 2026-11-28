// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "settings/mobile_render_budget.h"

namespace rb_blitz::platform {
// Sample live iOS/Metal limits. Throughput calibration is only run at startup.
settings::MobileRenderBudget IOSRenderBudget(bool measure_throughput);
}
