// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <filesystem>

namespace rb_blitz::diag::framerate_probe {

// Diagnostic counters for the guest's complete main-loop draw and present routine.
// Both are off unless probe_framerate is enabled at boot.
void CompleteIteration();
void CompleteGuestPresent();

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
