// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>

#if defined(RB_BLITZ_IOS)
#include "diag/ios_swap_cadence.h"
#endif

namespace rb_blitz::diag::framerate_probe {

// Diagnostic counters for the guest's complete main-loop draw and present routine.
// Both are off unless probe_framerate is enabled at boot.
void CompleteIteration();
void CompleteGuestPresent();
#if defined(RB_BLITZ_IOS)
uint64_t IOSGuestPresentSequence();
void CaptureIOSResizeSwaps(uint32_t attempt, int source_height, bool gameplay);
// Advances the cursor to the latest guest swap. Start a new sample window at
// IOSGuestPresentSequence() when changing routes or resuming tier observations.
IOSSwapCadence ReadIOSSwapCadence(uint64_t& cursor, bool include_tails = false);
void ResetIOSSwapCadence();
#endif

// Opt-in timing for completed guest draws and swap calls. A checkpoint saves
// the latest 65,536 records while keeping the capture open across suspension.
void StartFrameCapture(const std::filesystem::path& user_data_root);
void CheckpointFrameCapture();
void StopFrameCapture();
bool FrameCaptureActive();

enum class FrameRoute : uint8_t {
  kUnknown,
  kInterface,
  kTransition,
  kSongLoading,
  kActiveSong,
  kPaused,
  kResults,
};
void ObserveFrameRoute(FrameRoute route, uint64_t attempt_id);

}  // namespace rb_blitz::diag::framerate_probe
