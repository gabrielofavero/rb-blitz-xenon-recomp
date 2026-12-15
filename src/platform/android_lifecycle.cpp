// SPDX-License-Identifier: GPL-2.0-only
#include "platform/android_lifecycle.h"

#include <android/thermal.h>
#include <jni.h>
#include <sys/resource.h>
#include <atomic>
#include <chrono>
#include <limits>
#include <memory>
#include <mutex>

#include "hooks/render_settings.h"
#include "platform/ios_auto_pause.h"
#include "platform/mobile_window_geometry.h"

#include <rex/apu/audio_system.h>
#include <rex/diagnostics/compile_trace.h>
#include <rex/gpu/graphics_presentation.h>
#include <rex/logging/log_category.h>

namespace rb_blitz::platform {
namespace {

std::mutex pause_mutex;
IOSAutoPause pause_state;
std::atomic<bool> app_active{true};
std::atomic<unsigned> activation_generation{0};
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
  if (app_active.exchange(active, std::memory_order_relaxed) != active)
    activation_generation.fetch_add(1, std::memory_order_relaxed);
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

void SampleAndroidPerformance(int requested_fps) {
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;
  struct Sample {
    Clock::time_point at;
    rex::gpu::PresentationState frames;
    unsigned generation = 0;
    int limit = 0;
  };
  thread_local Sample previous;
  const auto now = Clock::now();
  if (!app_active.load(std::memory_order_relaxed) ||
      (previous.at != Clock::time_point{} && now - previous.at < 10s)) return;

  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  if (!presentation) return;
  const auto current = Sample{now, presentation->GetPresentationState(),
                              activation_generation.load(std::memory_order_relaxed), requested_fps};
  const bool continuous = previous.at != Clock::time_point{} &&
      previous.generation == current.generation && previous.limit == requested_fps &&
      current.frames.guest_output_refresh >= previous.frames.guest_output_refresh &&
      current.frames.successful_ui_present >= previous.frames.successful_ui_present;
  const double seconds = continuous ? std::chrono::duration<double>(now - previous.at).count() : 0.0;
  const double guest = continuous ?
      (current.frames.guest_output_refresh - previous.frames.guest_output_refresh) / seconds : 0.0;
  const double paint = continuous ?
      (current.frames.successful_ui_present - previous.frames.successful_ui_present) / seconds : 0.0;
  previous = current;

  static const std::unique_ptr<AThermalManager, decltype(&AThermal_releaseManager)> thermal(
      AThermal_acquireManager(), AThermal_releaseManager);
  const int status = thermal ? AThermal_getCurrentThermalStatus(thermal.get()) : ATHERMAL_STATUS_ERROR;
  const float headroom = thermal ? AThermal_getThermalHeadroom(thermal.get(), 0)
                                 : std::numeric_limits<float>::quiet_NaN();
  struct rusage usage {};
  const bool has_usage = getrusage(RUSAGE_SELF, &usage) == 0;
  const auto cpu_ms = [](const timeval& time) { return time.tv_sec * 1000LL + time.tv_usec / 1000; };
  const auto internal = settings::CurrentInternalRenderSize();
  const auto* audio = REX_INTERFACE(rex::apu::IAudioSystem);
  const auto stats = audio ? audio->GetStats() : rex::apu::AudioStats{};
  REXLOG_INFO("android_power: host_us={} sample_s={:.1f} continuous={} thermal_status={} "
              "thermal_headroom={:.3f} fps_limit={} guest_fps={:.2f} ui_present_fps={:.2f} "
              "internal={}x{} user_cpu_ms_total={} system_cpu_ms_total={} peak_rss_kib={} "
              "audio_underruns_total={} audio_queued_frames={}",
              rex::diagnostics::compile_trace::Now(), seconds, continuous, status, headroom,
              requested_fps, guest, paint, internal.width, internal.height,
              has_usage ? cpu_ms(usage.ru_utime) : -1, has_usage ? cpu_ms(usage.ru_stime) : -1,
              has_usage ? usage.ru_maxrss : -1, stats.underruns, stats.queued_frames);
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
