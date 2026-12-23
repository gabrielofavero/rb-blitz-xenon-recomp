// SPDX-License-Identifier: GPL-2.0-only
#include "platform/android_lifecycle.h"

#include <android/performance_hint.h>
#include <android/thermal.h>
#include <dlfcn.h>
#include <jni.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <fstream>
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
bool song_active = false;
// Odd generations admit samples. Keep a draw that spans suspension from
// reporting into the session opened after foregrounding.
std::atomic_uint32_t hint_generation{0};
std::mutex geometry_mutex;
MobileWindowSample surface_geometry;

// KGSL exposes these frequencies on some Adreno devices. Access may be
// denied or absent on other devices, so record an unavailable value.
int64_t ReadGpuFrequency(const char* path) {
  std::ifstream stream(path);
  int64_t hz = 0;
  if (!(stream >> hz) || hz <= 0) return -1;
  return hz;
}

struct PerformanceHintApi {
  using GetManager = APerformanceHintManager* (*)();
  using CreateSession = APerformanceHintSession* (*)(APerformanceHintManager*, const int32_t*,
                                                     size_t, int64_t);
  using ReportDuration = int (*)(APerformanceHintSession*, int64_t);
  using CloseSession = void (*)(APerformanceHintSession*);

  // Android 12 installations lack these NDK symbols. Keep the loader reference
  // for the lifetime of the app so all published function pointers stay valid.
  void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
  GetManager get_manager = Load<GetManager>("APerformanceHint_getManager");
  CreateSession create = Load<CreateSession>("APerformanceHint_createSession");
  ReportDuration report = Load<ReportDuration>("APerformanceHint_reportActualWorkDuration");
  CloseSession close = Load<CloseSession>("APerformanceHint_closeSession");

  template <typename Proc>
  Proc Load(const char* name) const {
    return library ? reinterpret_cast<Proc>(dlsym(library, name)) : nullptr;
  }

  bool Available() const { return get_manager && create && report && close; }
};

const PerformanceHintApi& HintApi() {
  static const PerformanceHintApi api;
  return api;
}

APerformanceHintSession* hint_session = nullptr;
int32_t hint_thread = 0;
int hint_fps = 0;

void CloseHintSession() {
  if (hint_session) HintApi().close(hint_session);
  hint_session = nullptr;
}

void UpdateHintActivity() {
  const bool enabled = app_active.load(std::memory_order_relaxed) && song_active;
  if (enabled == bool(hint_generation.load(std::memory_order_relaxed) & 1)) return;
  hint_generation.fetch_add(1, std::memory_order_relaxed);
  if (!enabled) {
    CloseHintSession();
    hint_thread = 0;
    hint_fps = 0;
  }
}

int64_t ThreadCpuNanoseconds() {
  timespec cpu{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu) != 0) return 0;
  return int64_t{cpu.tv_sec} * 1'000'000'000 + cpu.tv_nsec;
}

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
  UpdateHintActivity();
}

void SetAndroidInSong(bool in_song) {
  std::lock_guard lock(pause_mutex);
  pause_state.SetInSong(in_song);
  song_active = in_song;
  UpdateHintActivity();
}

AndroidFrameWorkSample BeginAndroidFrameWork() {
  const auto generation = hint_generation.load(std::memory_order_relaxed);
  if (!(generation & 1) || !HintApi().Available()) return {};
  return {ThreadCpuNanoseconds(), generation};
}

void CompleteAndroidFrameWork(AndroidFrameWorkSample sample, int fps) {
  if (!sample.cpu_start_ns) return;
  const auto cpu_ns = ThreadCpuNanoseconds() - sample.cpu_start_ns;
  if (cpu_ns <= 0) return;

  std::lock_guard lock(pause_mutex);
  if (sample.generation != hint_generation.load(std::memory_order_relaxed)) return;

  const int32_t thread = gettid();
  const auto& api = HintApi();
  if (thread != hint_thread || fps != hint_fps) {
    CloseHintSession();
    hint_thread = thread;
    hint_fps = fps;
    // An uncapped loop has no frame deadline to report to Android.
    if (fps > 0) {
      if (auto* manager = api.get_manager()) {
        hint_session = api.create(manager, &thread, 1, 1'000'000'000LL / fps);
      }
    }
  }
  if (hint_session && api.report(hint_session, cpu_ns) != 0) CloseHintSession();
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
    int64_t guest_cpu_ns = 0;
  };
  thread_local Sample previous;
  const auto now = Clock::now();
  if (!app_active.load(std::memory_order_relaxed) ||
      (previous.at != Clock::time_point{} && now - previous.at < 10s)) return;

  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  if (!presentation) return;
  const auto current = Sample{now, presentation->GetPresentationState(),
                              activation_generation.load(std::memory_order_relaxed), requested_fps,
                              ThreadCpuNanoseconds()};
  const bool continuous = previous.at != Clock::time_point{} &&
      previous.generation == current.generation && previous.limit == requested_fps &&
      current.frames.guest_output_refresh >= previous.frames.guest_output_refresh &&
      current.frames.successful_ui_present >= previous.frames.successful_ui_present;
  const double seconds = continuous ? std::chrono::duration<double>(now - previous.at).count() : 0.0;
  const double guest = continuous ?
      (current.frames.guest_output_refresh - previous.frames.guest_output_refresh) / seconds : 0.0;
  const double paint = continuous ?
      (current.frames.successful_ui_present - previous.frames.successful_ui_present) / seconds : 0.0;
  const auto guest_cpu_ns = continuous && previous.guest_cpu_ns > 0 &&
      current.guest_cpu_ns >= previous.guest_cpu_ns ? current.guest_cpu_ns - previous.guest_cpu_ns : -1;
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
  const int64_t gpu_freq_hz = ReadGpuFrequency("/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq");
  const int64_t gpu_max_freq_hz = ReadGpuFrequency("/sys/class/kgsl/kgsl-3d0/devfreq/max_freq");
  REXLOG_INFO("android_power: host_us={} sample_s={:.1f} continuous={} thermal_status={} "
              "thermal_headroom={:.3f} fps_limit={} guest_fps={:.2f} ui_present_fps={:.2f} "
              "guest_thread={} guest_thread_cpu_ms={} guest_refresh_total={} ui_present_total={} "
              "internal={}x{} user_cpu_ms_total={} system_cpu_ms_total={} peak_rss_kib={} "
              "audio_underruns_total={} audio_queued_frames={} kgsl_freq_hz={} kgsl_max_freq_hz={}",
              rex::diagnostics::compile_trace::Now(), seconds, continuous, status, headroom,
              requested_fps, guest, paint, gettid(), guest_cpu_ns >= 0 ? guest_cpu_ns / 1e6 : -1.0,
              current.frames.guest_output_refresh, current.frames.successful_ui_present,
              internal.width, internal.height,
              has_usage ? cpu_ms(usage.ru_utime) : -1, has_usage ? cpu_ms(usage.ru_stime) : -1,
              has_usage ? usage.ru_maxrss : -1, stats.underruns, stats.queued_frames,
              gpu_freq_hz, gpu_max_freq_hz);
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
