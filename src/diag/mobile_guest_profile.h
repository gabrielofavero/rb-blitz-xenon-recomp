// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>

namespace rb_blitz::diag {
void StartMobileGuestProfile(const std::filesystem::path& user_root);
void CheckpointMobileGuestProfile();
}  // namespace rb_blitz::diag
