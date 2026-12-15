// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>

namespace rb_blitz::platform {

struct MobileWindowSample;
struct AndroidFrameWorkSample {
  int64_t cpu_start_ns = 0;
  uint32_t generation = 0;
};

void SetAndroidActive(bool active);
void SetAndroidInSong(bool in_song);
AndroidFrameWorkSample BeginAndroidFrameWork();
void CompleteAndroidFrameWork(AndroidFrameWorkSample sample, int fps);
bool ConsumeAndroidAutoPause();
void CompleteAndroidWindowSample(MobileWindowSample& sample);
void SampleAndroidPerformance(int requested_fps);

}  // namespace rb_blitz::platform
