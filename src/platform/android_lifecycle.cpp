// SPDX-License-Identifier: GPL-2.0-only
#include "platform/android_lifecycle.h"

#include <jni.h>
#include <mutex>

#include "platform/ios_auto_pause.h"
#include "platform/mobile_window_geometry.h"

namespace rb_blitz::platform {
namespace {

std::mutex pause_mutex;
IOSAutoPause pause_state;
std::mutex geometry_mutex;
MobileWindowSample surface_geometry;

MobileOrientation AndroidOrientation(int quarter_turns) {
  switch (quarter_turns) {
    case 0:
    case 2: return MobileOrientation::kPortrait;
    case 1: return MobileOrientation::kLandscapeLeft;
    case 3: return MobileOrientation::kLandscapeRight;
    default: return MobileOrientation::kUnknown;
  }
}

}  // namespace

void SetAndroidActive(bool active) {
  std::lock_guard lock(pause_mutex);
  pause_state.SetActive(active);
}

void SetAndroidInSong(bool in_song) {
  std::lock_guard lock(pause_mutex);
  pause_state.SetInSong(in_song);
}

bool ConsumeAndroidAutoPause() {
  std::lock_guard lock(pause_mutex);
  return pause_state.Consume();
}

void CompleteAndroidWindowSample(MobileWindowSample& sample) {
  std::lock_guard lock(geometry_mutex);
  sample.surface = surface_geometry.surface;
  sample.active = sample.active && surface_geometry.active;
  if (sample.logical_width != surface_geometry.logical_width ||
      sample.logical_height != surface_geometry.logical_height ||
      sample.drawable_width != surface_geometry.drawable_width ||
      sample.drawable_height != surface_geometry.drawable_height) {
    sample.orientation = MobileOrientation::kUnknown;
    return;
  }
  sample.orientation = surface_geometry.orientation;
  sample.safe_x = surface_geometry.safe_x;
  sample.safe_y = surface_geometry.safe_y;
  sample.safe_width = surface_geometry.safe_width;
  sample.safe_height = surface_geometry.safe_height;
}

}  // namespace rb_blitz::platform

extern "C" JNIEXPORT void JNICALL Java_org_rbblitz_android_BlitzActivity_publishWindowGeometry(
    JNIEnv*, jclass, jlong generation, jboolean active, jint quarter_turns,
    jint width, jint height, jint left, jint top, jint right, jint bottom) {
  using namespace rb_blitz::platform;
  std::lock_guard lock(geometry_mutex);
  if (static_cast<uint64_t>(generation) < surface_geometry.surface) return;
  surface_geometry = {.surface = static_cast<uint64_t>(generation),
                      .logical_width = width, .logical_height = height,
                      .drawable_width = width, .drawable_height = height,
                      .safe_x = left, .safe_y = top,
                      .safe_width = width - left - right, .safe_height = height - top - bottom,
                      .orientation = AndroidOrientation(quarter_turns), .active = active != JNI_FALSE};
}
