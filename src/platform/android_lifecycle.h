// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace rb_blitz::platform {

struct MobileWindowSample;

void SetAndroidActive(bool active);
void SetAndroidInSong(bool in_song);
bool ConsumeAndroidAutoPause();
void CompleteAndroidWindowSample(MobileWindowSample& sample);
void SampleAndroidPerformance(int requested_fps);

}  // namespace rb_blitz::platform
