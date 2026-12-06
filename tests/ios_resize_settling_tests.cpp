// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "settings/ios_resize_settling.h"

using namespace std::chrono_literals;
using rb_blitz::settings::IOSResizeGPUProgress;
using rb_blitz::settings::IOSResizeHold;
using rb_blitz::settings::IOSResizeSettling;

namespace {
constexpr IOSResizeSettling::Clock::time_point zero{};
constexpr IOSResizeGPUProgress completed{7, 235, 510, true};

void WaitForMatchingRetirement() {
  rb_blitz::test::BeginCase("iOS resize waits for a matching retired GPU resize");
  IOSResizeSettling settle;
  CHECK_EQ(settle.Observe(zero, std::nullopt, false, true), IOSResizeHold::kReady);
  settle.Commit(235, 510, 6);
  CHECK_EQ(settle.Observe(zero + 1s, std::nullopt, true, true), IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 10s, IOSResizeGPUProgress{6, 235, 510, true}, true, false),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 20s, IOSResizeGPUProgress{7, 248, 540, true}, true, true),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 60s, IOSResizeGPUProgress{7, 235, 510, false}, true, true),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 70s, completed, true, true), IOSResizeHold::kCadence);
  CHECK_EQ(settle.Observe(zero + 72s, completed, true, true), IOSResizeHold::kThermal);
  CHECK_EQ(settle.Observe(zero + 79s, completed, true, true), IOSResizeHold::kThermal);
  CHECK_EQ(settle.Observe(zero + 80s, completed, true, true), IOSResizeHold::kReady);
}

void RequireContinuousWindow() {
  rb_blitz::test::BeginCase("retirement still needs a fresh uninterrupted window after a route change");
  IOSResizeSettling settle;
  settle.Commit(235, 510, 6);
  CHECK_EQ(settle.Observe(zero + 1s, completed, true, true), IOSResizeHold::kCadence);
  settle.ResetCadence();
  CHECK_EQ(settle.Observe(zero + 20s, completed, true, true), IOSResizeHold::kCadence);
  CHECK_EQ(settle.Observe(zero + 30s, completed, false, true), IOSResizeHold::kCadence);
  CHECK_EQ(settle.Observe(zero + 32s, completed, true, false), IOSResizeHold::kReady);
  settle.Commit(221, 480, 7);
  CHECK_EQ(settle.Observe(zero + 34s, completed, true, false), IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 36s, IOSResizeGPUProgress{8, 221, 480, true}, true, false),
           IOSResizeHold::kReady);
  CHECK_EQ(settle.Observe(zero + 38s, IOSResizeGPUProgress{8, 221, 480, true}, true, false),
           IOSResizeHold::kReady);
}

void RestartForNewMatchingSubmission() {
  rb_blitz::test::BeginCase("a later submission for the same size restarts thermal observation");
  IOSResizeSettling settle;
  settle.Commit(235, 510, 6);
  CHECK_EQ(settle.Observe(zero + 1s, completed, true, true), IOSResizeHold::kCadence);
  CHECK_EQ(settle.Observe(zero + 10s, completed, true, true), IOSResizeHold::kThermal);
  constexpr IOSResizeGPUProgress later{9, 235, 510, true};
  CHECK_EQ(settle.Observe(zero + 12s, later, true, true), IOSResizeHold::kCadence);
  CHECK_EQ(settle.Observe(zero + 21s, later, true, true), IOSResizeHold::kThermal);
  CHECK_EQ(settle.Observe(zero + 22s, later, true, true), IOSResizeHold::kReady);
}
}  // namespace

int main() {
  WaitForMatchingRetirement();
  RequireContinuousWindow();
  RestartForNewMatchingSubmission();
  rb_blitz::test::BeginCase("rapid reversal requires the newer geometry even at the same size");
  IOSResizeSettling settle;
  settle.Commit(235, 510, 6, 101);
  settle.Retag(235, 510, 103);
  settle.Retag(235, 510, 102);
  settle.Retag(260, 510, 104);
  CHECK_EQ(settle.Observe(zero, IOSResizeGPUProgress{7, 235, 510, true, 101}, true, false),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 1s, IOSResizeGPUProgress{6, 235, 510, true, 103}, true, false),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 1s, IOSResizeGPUProgress{8, 235, 510, false, 103}, true, false),
           IOSResizeHold::kGPU);
  CHECK_EQ(settle.Observe(zero + 2s, IOSResizeGPUProgress{8, 235, 510, true, 103}, true, false),
           IOSResizeHold::kReady);
  settle.Retag(235, 510, 104);
  CHECK_EQ(settle.Observe(zero + 3s, std::nullopt, true, false), IOSResizeHold::kReady);
  return rb_blitz::test::Finish();
}
