// SPDX-License-Identifier: GPL-2.0-only
#include "diag/framerate_probe.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "hooks/content_progress.h"
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
#include "hooks/settings_bridge_hooks.h"
#endif
#include "settings/runtime_settings.h"
#if defined(RB_BLITZ_IOS)
#include "platform/ios_runtime.h"
#elif defined(RB_BLITZ_ANDROID)
#include "platform/android_lifecycle.h"
#endif
#include <rex/diagnostics/compile_trace.h>
#include <rex/platform/thread.h>
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

REX_EXTERN(__imp__sub_82190218);
REX_EXTERN(__imp__sub_82470248);

namespace rb_blitz::diag::framerate_probe {
namespace {
using Clock = std::chrono::steady_clock;
namespace trace = rex::diagnostics::compile_trace;

#if defined(RB_BLITZ_IOS)
struct ResizeSwaps {
  uint32_t attempt = 0;
  uint16_t tier = 0;
  bool gameplay = false;
};
std::atomic<uint64_t> g_ios_guest_swaps{0};
std::atomic<ResizeSwaps> g_ios_resize_capture{ResizeSwaps{}};
std::mutex g_ios_cadence_mutex;
IOSSwapCadenceHistory g_ios_cadence;
Clock::time_point g_ios_previous_swap;
std::thread::id g_ios_previous_swap_thread;

void ObserveIOSResizeSwap() {
  struct Window {
    ResizeSwaps resize;
    unsigned remaining = 0;
    double first_ms = 0;
    double max_ms = 0;
  };
  constexpr unsigned kIntervals = 5;
  thread_local Window window;
  thread_local Clock::time_point previous;
  const auto now = Clock::now();
  if (const auto resize = g_ios_resize_capture.exchange({}, std::memory_order_relaxed); resize.tier) {
    window = {resize, kIntervals};
    REXLOG_INFO("render: iOS resize first guest swap attempt={} context={} tier={}p",
                resize.attempt, resize.gameplay ? "gameplay" : "interface", resize.tier);
  }
  const auto elapsed = now - previous;
  if (window.remaining && previous != Clock::time_point{} && elapsed <= std::chrono::seconds(2)) {
    const double ms = std::chrono::duration<double, std::milli>(elapsed).count();
    if (window.remaining == kIntervals) window.first_ms = ms;
    window.max_ms = std::max(window.max_ms, ms);
    if (--window.remaining == 0)
      REXLOG_INFO("render: iOS resize cadence attempt={} context={} tier={}p first_swap_ms={:.2f} "
                  "max_swap_ms={:.2f} intervals={}", window.resize.attempt,
                  window.resize.gameplay ? "gameplay" : "interface", window.resize.tier,
                  window.first_ms, window.max_ms, kIntervals);
  } else if (elapsed > std::chrono::seconds(2)) {
    window = {};
  }
  previous = now;

  const auto thread = std::this_thread::get_id();
  std::lock_guard lock(g_ios_cadence_mutex);
  const auto sequence = g_ios_guest_swaps.fetch_add(1, std::memory_order_relaxed) + 1;
  const auto interval = std::chrono::duration_cast<std::chrono::microseconds>(now - g_ios_previous_swap);
  if (g_ios_previous_swap == Clock::time_point{} || thread != g_ios_previous_swap_thread ||
      interval.count() <= 0 || interval > std::chrono::seconds(2)) {
    g_ios_cadence.Reset(sequence);
  } else {
    g_ios_cadence.Record(sequence, static_cast<uint32_t>(interval.count()));
  }
  g_ios_previous_swap = now;
  g_ios_previous_swap_thread = thread;
}
#endif

rex::Setting<bool> probe_frame_timing{
    &rb_blitz::settings::TitleSettingOwner("blitz.diagnostics"), "probe_frame_timing", false,
    "Save bounded guest draw and swap timing at background entry on iOS and on title stop.",
    rex::kRestart};

// At two records per frame and 60 FPS, the ring retains about nine minutes.
// Overwrite the oldest entries so a capture includes the end of a longer session.
constexpr size_t kFrameTimingCapacity = 65536;
struct FrameTimingPoint {
  uint64_t timestamp_us = 0;
  uint64_t route_and_attempt = 0;
  trace::Phase phase = trace::Phase::kUnknown;
};

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
enum class PacingMode { kUncapped, kDiscovery, kNoWait, kSleep };

struct PacingTiming {
  int fps_limit = 0;
  PacingMode mode = PacingMode::kUncapped;
  int64_t sleep_requested_us = 0;
  int64_t wait_elapsed_us = 0;
};

const char* PacingModeName(PacingMode mode) {
  switch (mode) {
    case PacingMode::kUncapped: return "uncapped";
    case PacingMode::kDiscovery: return "discovery";
    case PacingMode::kNoWait: return "no_wait";
    case PacingMode::kSleep: return "sleep";
  }
  return "";
}
#endif

struct FrameTimingRecord {
  enum class Kind { kDraw, kSwap };
  Kind kind;
  uint64_t draw_id;
  FrameTimingPoint begin;
  FrameTimingPoint end;
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  PacingTiming pacing{};
#endif
};

struct FrameTimingCapture {
  std::filesystem::path path;
  std::vector<FrameTimingRecord> records;
  uint64_t total = 0;
  uint64_t anchor_steady_us = 0;
  int64_t anchor_unix_us = 0;
};

std::mutex g_timing_mutex;
std::mutex g_timing_file_mutex;
std::atomic<uint64_t> g_capture_generation{0};
std::atomic<uint64_t> g_draw_id{0};
// The route and attempt ID share one atomic snapshot for swap callbacks
// that happen off the guest main thread.
constexpr unsigned kRouteBits = 8;
constexpr uint64_t kRouteMask = (uint64_t{1} << kRouteBits) - 1;
std::atomic<uint64_t> g_route_and_attempt{0};
FrameTimingCapture g_capture;
uint64_t g_next_capture_generation = 0;

struct DrawContext {
  uint64_t generation = 0;
  uint64_t id = 0;
};
thread_local DrawContext g_current_draw;

const char* PhaseName(trace::Phase phase) {
  switch (phase) {
    case trace::Phase::kBoot: return "boot";
    case trace::Phase::kPreA: return "pre_a";
    case trace::Phase::kPostALoading: return "post_a_loading";
    case trace::Phase::kMenu: return "menu";
    case trace::Phase::kSongLoading: return "song_loading";
    case trace::Phase::kActiveSong: return "active_song";
    case trace::Phase::kPaused: return "paused";
    case trace::Phase::kUnknown:
    case trace::Phase::kCount: return "unknown";
  }
  return "unknown";
}

const char* RouteName(uint64_t route_and_attempt) {
  switch (static_cast<FrameRoute>(route_and_attempt & kRouteMask)) {
    case FrameRoute::kUnknown: return "unknown";
    case FrameRoute::kInterface: return "interface";
    case FrameRoute::kTransition: return "transition";
    case FrameRoute::kSongLoading: return "song_loading";
    case FrameRoute::kActiveSong: return "active_song";
    case FrameRoute::kPaused: return "paused";
    case FrameRoute::kResults: return "results";
  }
  return "unknown";
}

FrameTimingPoint CaptureTimingPoint() {
  return {trace::Now(), g_route_and_attempt.load(std::memory_order_relaxed),
          trace::Enabled() ? trace::CurrentPhase() : trace::Phase::kUnknown};
}

void RecordFrameTiming(uint64_t generation, FrameTimingRecord record) {
  std::lock_guard lock(g_timing_mutex);
  if (g_capture_generation.load(std::memory_order_relaxed) != generation) return;
  if (g_capture.records.size() < kFrameTimingCapacity)
    g_capture.records.push_back(record);
  else
    g_capture.records[g_capture.total % kFrameTimingCapacity] = record;
  ++g_capture.total;
}

class ScopedDrawTiming {
 public:
  ScopedDrawTiming() : generation_(g_capture_generation.load(std::memory_order_relaxed)) {
    if (!generation_) return;
    const uint64_t id = g_draw_id.fetch_add(1, std::memory_order_relaxed) + 1;
    previous_draw_ = std::exchange(g_current_draw, DrawContext{generation_, id});
    begin_ = CaptureTimingPoint();
  }

  ~ScopedDrawTiming() {
    if (generation_) g_current_draw = previous_draw_;
  }

  void Complete() {
    if (!generation_) return;
    const FrameTimingRecord record{FrameTimingRecord::Kind::kDraw, g_current_draw.id,
                                   begin_, CaptureTimingPoint()};
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
    // Close the draw span here. Attach the subsequent cap wait before publishing
    // the record so the capture buffer is locked only once per completed draw.
    record_ = record;
#else
    RecordFrameTiming(generation_, record);
#endif
  }

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  PacingTiming* Pacing() { return generation_ ? &record_.pacing : nullptr; }
  void RecordAfterPacing() const {
    if (generation_) RecordFrameTiming(generation_, record_);
  }
#endif

 private:
  uint64_t generation_;
  FrameTimingPoint begin_;
  DrawContext previous_draw_;
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  FrameTimingRecord record_{};
#endif
};

// The draw runs on the main guest thread. The present routine may also be reached
// by a second graphics path, so keep its count atomic for the once-per-second read.
std::atomic<uint64_t> g_guest_presents{0};
std::atomic<uint64_t> g_song_clock_samples{0};
std::atomic<double> g_song_clock_raw{0.0};
std::atomic<double> g_song_clock_filtered{0.0};
uint64_t g_draws = 0;
uint64_t g_previous_draws = 0;
uint64_t g_previous_presents = 0;
uint64_t g_previous_song_clock_samples = 0;
Clock::time_point g_window_start{};
bool g_started = false;

void WriteFrameCapture(const FrameTimingCapture& capture) {
  if (capture.records.empty()) return;

  // The ordinal identifies this event within the capture. A zero draw ID
  // leaves swaps from other guest threads unassociated.
  const auto temporary = capture.path.parent_path() / ".guest-frame-timing.csv.tmp";
  std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
  if (!out) {
    REXLOG_WARN("frame_timing: could not open {}", temporary.string());
    return;
  }
  out << "event_id,event,draw_id,begin_us,end_us,begin_phase,end_phase,"
         "begin_route,end_route,begin_attempt,end_attempt,"
         "anchor_steady_us,anchor_unix_us";
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  out << ",fps_limit,pace_mode,pace_sleep_requested_us,pace_wait_elapsed_us";
#endif
  out << '\n';
  const uint64_t first = capture.total - capture.records.size();
  for (uint64_t index = first; index < capture.total; ++index) {
    const auto& record = capture.records[index % kFrameTimingCapacity];
    out << index + 1 << ',' << (record.kind == FrameTimingRecord::Kind::kDraw ? "draw" : "swap")
        << ',' << record.draw_id << ',' << record.begin.timestamp_us << ',' << record.end.timestamp_us
        << ',' << PhaseName(record.begin.phase) << ',' << PhaseName(record.end.phase)
        << ',' << RouteName(record.begin.route_and_attempt)
        << ',' << RouteName(record.end.route_and_attempt)
        << ',' << (record.begin.route_and_attempt >> kRouteBits)
        << ',' << (record.end.route_and_attempt >> kRouteBits)
        << ',' << capture.anchor_steady_us << ',' << capture.anchor_unix_us;
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
    if (record.kind == FrameTimingRecord::Kind::kDraw) {
      const auto& pacing = record.pacing;
      out << ',' << pacing.fps_limit << ',' << PacingModeName(pacing.mode) << ','
          << pacing.sleep_requested_us << ',' << pacing.wait_elapsed_us;
    } else {
      out << ",,,,";
    }
#endif
    out << '\n';
  }
  out.close();
  if (out) {
    std::error_code error;
    std::filesystem::rename(temporary, capture.path, error);
    if (error) {
      REXLOG_WARN("frame_timing: could not replace {}: {}", capture.path.string(), error.message());
      std::filesystem::remove(temporary, error);
      return;
    }
    REXLOG_INFO("frame_timing: saved {} draw and swap records, {} overwritten: {}",
                capture.records.size(), first, capture.path.string());
  } else {
    REXLOG_WARN("frame_timing: could not write {}", temporary.string());
    std::error_code error;
    std::filesystem::remove(temporary, error);
  }
}
}  // namespace

void StartFrameCapture(const std::filesystem::path& user_data_root) {
  if (!probe_frame_timing.Get() || user_data_root.empty()) return;
  const auto directory = user_data_root / "Diagnostics";
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    REXLOG_WARN("frame_timing: could not create diagnostics directory: {}", error.message());
    return;
  }
  std::lock_guard lock(g_timing_mutex);
  g_capture = {};
  g_capture.path = directory / "guest-frame-timing.csv";
  g_capture.records.reserve(kFrameTimingCapacity);
  g_capture.anchor_steady_us = trace::Now();
  g_capture.anchor_unix_us = std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  g_route_and_attempt.store(0, std::memory_order_relaxed);
  g_capture_generation.store(++g_next_capture_generation, std::memory_order_release);
}

void CheckpointFrameCapture() {
  if (!FrameCaptureActive()) return;
  std::lock_guard file_lock(g_timing_file_mutex);
  FrameTimingCapture capture;
  {
    std::lock_guard lock(g_timing_mutex);
    if (!FrameCaptureActive()) return;
    capture = g_capture;
  }
  WriteFrameCapture(capture);
}

void StopFrameCapture() {
  if (!FrameCaptureActive()) return;
  std::lock_guard file_lock(g_timing_file_mutex);
  FrameTimingCapture capture;
  {
    std::lock_guard lock(g_timing_mutex);
    if (!g_capture_generation.exchange(0, std::memory_order_relaxed)) return;
    capture = std::exchange(g_capture, {});
  }
  WriteFrameCapture(capture);
}

bool FrameCaptureActive() {
  return g_capture_generation.load(std::memory_order_relaxed) != 0;
}

void ObserveFrameRoute(FrameRoute route, uint64_t attempt_id) {
  if (FrameCaptureActive())
    g_route_and_attempt.store((attempt_id << kRouteBits) | static_cast<uint64_t>(route),
                              std::memory_order_relaxed);
}

void CompleteGuestPresent() {
#if defined(RB_BLITZ_IOS)
  ObserveIOSResizeSwap();
#endif
  if (rb_blitz::settings::title::probe_framerate.Get()) {
    g_guest_presents.fetch_add(1, std::memory_order_relaxed);
  }
  if (const auto generation = g_capture_generation.load(std::memory_order_relaxed)) {
    const auto point = CaptureTimingPoint();
    const uint64_t draw_id = g_current_draw.generation == generation ? g_current_draw.id : 0;
    RecordFrameTiming(generation, {FrameTimingRecord::Kind::kSwap, draw_id,
                                   point, point});
  }
}

#if defined(RB_BLITZ_IOS)
uint64_t IOSGuestPresentSequence() {
  return g_ios_guest_swaps.load(std::memory_order_relaxed);
}

void CaptureIOSResizeSwaps(uint32_t attempt, int source_height, bool gameplay) {
  g_ios_resize_capture.store({attempt, static_cast<uint16_t>(source_height), gameplay},
                             std::memory_order_relaxed);
}

IOSSwapCadence ReadIOSSwapCadence(uint64_t& cursor, bool include_tails) {
  std::lock_guard lock(g_ios_cadence_mutex);
  const auto sequence = IOSGuestPresentSequence();
  return g_ios_cadence.Read(std::exchange(cursor, sequence), sequence, include_tails);
}

void ResetIOSSwapCadence() {
  std::lock_guard lock(g_ios_cadence_mutex);
  g_ios_previous_swap = {};
  g_ios_cadence.Reset(IOSGuestPresentSequence());
}
#endif

void ObserveSongClock(double raw, double filtered) {
  if (!rb_blitz::settings::title::probe_framerate.Get() || !std::isfinite(raw) ||
      !std::isfinite(filtered)) return;
  g_song_clock_raw.store(raw, std::memory_order_relaxed);
  g_song_clock_filtered.store(filtered, std::memory_order_relaxed);
  g_song_clock_samples.fetch_add(1, std::memory_order_relaxed);
}

void CompleteIteration() {
  if (!rb_blitz::settings::title::probe_framerate.Get()) return;
  const auto now = Clock::now();
  ++g_draws;
  if (!g_started) {
    g_window_start = now;
    g_started = true;
    return;
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      now - g_window_start).count();
  if (elapsed < 1000) return;
  const uint64_t presents = g_guest_presents.load(std::memory_order_relaxed);
  const uint64_t clock_samples = g_song_clock_samples.load(std::memory_order_relaxed);
  REXLOG_INFO("framerate_probe: window_ms={} guest_iterations={} guest_present_calls={} "
              "song_clock_samples={} song_clock_raw={} song_clock_filtered={} "
              "total_iterations={} total_present_calls={}",
              elapsed, g_draws - g_previous_draws, presents - g_previous_presents,
              clock_samples - g_previous_song_clock_samples,
              g_song_clock_raw.load(std::memory_order_relaxed),
              g_song_clock_filtered.load(std::memory_order_relaxed), g_draws, presents);
  g_previous_draws = g_draws;
  g_previous_presents = presents;
  g_previous_song_clock_samples = clock_samples;
  g_window_start = now;
}
}  // namespace rb_blitz::diag::framerate_probe

namespace {

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
using rb_blitz::diag::framerate_probe::PacingMode;
using rb_blitz::diag::framerate_probe::PacingTiming;
void PaceGuestFrame(int fps, PacingTiming* timing) {
#else
void PaceGuestFrame(int fps) {
#endif
  using Clock = std::chrono::steady_clock;
  thread_local auto last_frame = Clock::time_point::min();
#if defined(RB_BLITZ_IOS)
  rb_blitz::platform::SampleIOSPerformance(fps);
#elif defined(RB_BLITZ_ANDROID)
  rb_blitz::platform::SampleAndroidPerformance(fps);
#endif
  const auto now = Clock::now();
  if (!fps
#if !defined(RB_BLITZ_IOS) && !defined(RB_BLITZ_ANDROID)
      || rb_blitz::content_progress::IsFramerateUncapped()
#endif
  ) {
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
    if (timing) {
      timing->fps_limit = fps;
      timing->mode = fps ? PacingMode::kDiscovery : PacingMode::kUncapped;
    }
#endif
    last_frame = now;
    return;
  }
  const auto period = std::chrono::ceil<std::chrono::microseconds>(
      std::chrono::duration<double>(1.0 / fps));
  const auto deadline = last_frame + period;
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  auto wait_start = now;
  if (timing) {
    timing->fps_limit = fps;
    timing->mode = PacingMode::kNoWait;
  }
#endif
  if (now < deadline) {
    const auto delay = std::chrono::ceil<std::chrono::microseconds>(deadline - now);
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
    if (timing) {
      timing->mode = PacingMode::kSleep;
      timing->sleep_requested_us = delay.count();
      wait_start = Clock::now();
    }
#endif
    rex::platform::SleepFor(delay);
  }
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  // Preserve the selected cadence across small timer overshoots.
  const auto woke = Clock::now();
  last_frame = woke < deadline + period / 2 ? deadline : woke;
#else
  // Rebase after stalls and sleep overshoot so later frames do not bunch up.
  last_frame = Clock::now();
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  if (timing && timing->mode == PacingMode::kSleep) {
    timing->wait_elapsed_us =
        std::chrono::duration_cast<std::chrono::microseconds>(last_frame - wait_start).count();
  }
#endif
#endif
}

}  // namespace

// `sub_82190568` calls this at 0x82190644 and immediately branches back to
// 0x821905AC. Pace completed iterations before the next update starts.
REX_HOOK_RAW(sub_82190218) {
#if defined(RB_BLITZ_IOS)
  rb_blitz::platform::WaitForIOSForeground();
#endif
#if defined(RB_BLITZ_IOS) || defined(RB_BLITZ_ANDROID)
  rb_blitz::settings::bridge::ApplyPendingMobilePerformancePlus();
#endif
#if defined(RB_BLITZ_ANDROID)
  const auto android_work = rb_blitz::platform::BeginAndroidFrameWork();
#endif
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  rb_blitz::diag::framerate_probe::ScopedDrawTiming frame_timing;
#endif
  {
#if !defined(_WIN32) || defined(RB_BLITZ_XBOX_UWP)
    rb_blitz::diag::framerate_probe::ScopedDrawTiming frame_timing;
#endif
    rex::diagnostics::compile_trace::Scope trace_draw(
        rex::diagnostics::compile_trace::Event::kGuestWork, "guest.main_loop_draw", 0x82190218);
    __imp__sub_82190218(ctx, base);
    frame_timing.Complete();
    trace_draw.Success();
  }
  const int fps = rb_blitz::settings::FrameRateLimit(rb_blitz::settings::title::fps_limit.Get());
#if defined(RB_BLITZ_ANDROID)
  rb_blitz::platform::CompleteAndroidFrameWork(android_work, fps);
#endif
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  PaceGuestFrame(fps, frame_timing.Pacing());
  frame_timing.RecordAfterPacing();
#else
  PaceGuestFrame(fps);
#endif
  rb_blitz::diag::framerate_probe::CompleteIteration();
}

// Blitz's only direct call to this 32-sample clock filter is at 0x8245D55C.
// Record its argument and return without changing either, then correlate the
// sample cadence and filter drift with the completed draw count.
REX_HOOK_RAW(sub_82470248) {
  const double raw = ctx.f1.f64;
  __imp__sub_82470248(ctx, base);
  rb_blitz::diag::framerate_probe::ObserveSongClock(raw, ctx.f1.f64);
}
