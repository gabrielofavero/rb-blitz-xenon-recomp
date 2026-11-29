// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <memory>

namespace rex::ui { class IDialog; }

namespace rb_blitz::ui::fps {
std::unique_ptr<rex::ui::IDialog> CreateOverlay();
}
