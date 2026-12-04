// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace rb_blitz::dlc {

// Capture the pending downloads on the guest UI thread before entering the
// native discovery screen. Boot and other native entries capture their own list.
void CaptureDownloadDiscoveryIntent();
void ClearDownloadDiscoveryIntent();

}  // namespace rb_blitz::dlc
