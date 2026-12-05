// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace rb_blitz::platform {

enum class ScreenshotSaveResult { kSaved, kFailed, kAccessDenied };

// Copies the PNG before returning and reports completion once the library has
// accepted or rejected the capture. The callback may run on another thread.
void SaveScreenshotToLibrary(std::span<const uint8_t> png, const std::string& filename,
                             void (*finished)(ScreenshotSaveResult));

}  // namespace rb_blitz::platform
