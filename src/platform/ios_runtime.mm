// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_runtime.h"
#include "platform/ios_auto_pause.h"
#include "platform/ios_display.h"
#include "platform/ios_playback_clock.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <stdexcept>
#include <condition_variable>
#include <cstdio>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <sys/resource.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <os/proc.h>
#include <unistd.h>
#include "diag/framerate_probe.h"
#include "fs/ios_documents.h"
#include "hooks/render_settings.h"
#include "platform/ios_render_budget.h"
#include <rex/apu/audio_system.h>
#include <rex/diagnostics/compile_trace.h>
#include <rex/gpu/graphics_presentation.h>
#include <rex/gpu/graphics_resize_memory.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/version.h>
#import <Foundation/Foundation.h>
#import <AVFAudio/AVFAudio.h>
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <dispatch/dispatch.h>

@interface RBBLitzRefreshHintTarget : NSObject
- (void)displayTick:(CADisplayLink*)link;
@end

@implementation RBBLitzRefreshHintTarget
- (void)displayTick:(CADisplayLink*)link {
  (void)link;  // The Vulkan presenter owns frame submission.
}
@end

namespace rb_blitz::platform {
namespace {
std::mutex g_activation_mutex;
std::condition_variable g_activation_changed;
bool g_active = true;
IOSAutoPause g_auto_pause;
IOSPlaybackClock g_playback_clock;
id g_audio_interruption_observer;
id g_screenshot_observer;
std::atomic<bool> g_timing_sensitive{false};
std::atomic<unsigned> g_activation_generation{0};

void MarkFrameTimingDiscontinuity() {
  diag::framerate_probe::ResetIOSSwapCadence();
  g_activation_generation.fetch_add(1, std::memory_order_relaxed);
}

void InvalidateRefreshHint(void* retained_link) {
  if (!retained_link) return;
  CADisplayLink* link = (__bridge_transfer CADisplayLink*)retained_link;
  if (NSThread.isMainThread) [link invalidate];
  else dispatch_async(dispatch_get_main_queue(), ^{ [link invalidate]; });
}

std::string_view ThermalStateName(NSProcessInfoThermalState state) {
  switch (state) {
    case NSProcessInfoThermalStateNominal: return "nominal";
    case NSProcessInfoThermalStateFair: return "fair";
    case NSProcessInfoThermalStateSerious: return "serious";
    case NSProcessInfoThermalStateCritical: return "critical";
  }
  return "unknown";
}

struct CPUSeconds {
  double user;
  double system;
};

std::optional<CPUSeconds> ProcessCPUSeconds() {
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0) return {};
  const auto seconds = [](const timeval& time) {
    return double(time.tv_sec) + double(time.tv_usec) / 1'000'000.0;
  };
  return CPUSeconds{seconds(usage.ru_utime), seconds(usage.ru_stime)};
}

uint64_t ProcessFootprint() {
  task_vm_info_data_t info{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
      KERN_SUCCESS || count < TASK_VM_INFO_REV1_COUNT) return 0;
  return info.phys_footprint;
}

// Keep the records that bracket a resize even if the process is killed
// before the regular log flushes. The SDK serializes calls to this sink.
class IOSCrashLog final : public rex::log::ILogSink {
 public:
  ~IOSCrashLog() override {
    if (fd_ >= 0) close(fd_);
  }

  bool Open(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return false;
    path_ = directory / "crash-context.log";
    older_ = directory / "crash-context.1.log";
    const bool has_current = std::filesystem::exists(path_, error);
    if (error) return false;
    const bool has_older = std::filesystem::exists(older_, error);
    if (error) return false;
    if (has_current || has_older) {
      const auto previous = directory / "previous-crash-context.log";
      const auto previous_older = directory / "previous-crash-context.1.log";
      if (has_current && rename(path_.c_str(), previous.c_str()) != 0) return false;
      if (has_older) {
        // If the prior process stopped during rotation, its newest file is .1.
        const auto& destination = has_current ? previous_older : previous;
        if (rename(older_.c_str(), destination.c_str()) != 0) return false;
      }
      if (!has_current || !has_older) {
        std::filesystem::remove(previous_older, error);
        if (error) return false;
      }
    }
    return OpenFile();
  }

  void Write(const rex::log::Message& message) override {
    if (fd_ < 0) return;
    const auto text = message.text;
    const bool resize = text.starts_with("render: iOS resize") ||
                        text.starts_with("iOS resize published");
    if (resize) watch_until_ = message.time + std::chrono::seconds(1);
    const bool allocation = message.time <= watch_until_ &&
        (text.starts_with("VulkanTextureCache: scaled resolve block") ||
         text.starts_with("MoltenVK: demand-paged host backing") ||
         text.starts_with("Render target cache cleanup:") ||
         (text.starts_with("Vulkan ") && text.contains("render target allocation:")) ||
         text.starts_with("Grew RGBA8 render target") ||
         text.starts_with("Grew depth/stencil render target"));
    const bool lifecycle = text.starts_with("ios_lifecycle:");
    const bool failure = message.level >= rex::log::Level::kError;
    if (!resize && !allocation && !lifecycle && !failure &&
        !text.starts_with("ios_crash_context:") && !text.starts_with("ios_power:") &&
        !text.starts_with("ios_metal_memory:") && !text.starts_with("ios_vulkan_memory:"))
      return;

    auto line = rex::log::FormatLine(message, {.timestamp = rex::log::TimestampStyle::kDateTime,
                                              .thread = true, .color = false});
    if (resize || allocation || lifecycle || failure) {
      line += std::format(" footprint_mib={} headroom_mib={}", ProcessFootprint() >> 20,
                          os_proc_available_memory() >> 20);
    }
    line.push_back('\n');
    const std::string_view record(line);
    if (record.size() > kMaxBytes) return;
    if (bytes_ + record.size() > kMaxBytes) {
      if (rename(path_.c_str(), older_.c_str()) != 0) return;
      close(fd_);
      if (!OpenFile()) return;
    }
    // A completed write reaches the kernel even if the process dies on the
    // next instruction. No fsync is needed to survive an app-only kill.
    std::string_view pending = record;
    while (!pending.empty()) {
      const auto written = write(fd_, pending.data(), pending.size());
      if (written < 0 && errno == EINTR) continue;
      if (written <= 0) return;
      pending.remove_prefix(static_cast<size_t>(written));
      bytes_ += static_cast<size_t>(written);
    }
  }

  void Flush() override {}

 private:
  bool OpenFile() {
    fd_ = open(path_.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    bytes_ = 0;
    return fd_ >= 0;
  }

  static constexpr size_t kMaxBytes = 512 * 1024;
  std::filesystem::path path_, older_;
  int fd_ = -1;
  size_t bytes_ = 0;
  std::chrono::system_clock::time_point watch_until_{};
};

std::unique_ptr<IOSCrashLog> g_crash_log;
std::optional<rex::ScopeGuard> g_crash_log_registration;

void LogIOSGraphicsSample(uint64_t host_us) {
  if (const auto metal = ReadIOSMetalMemory()) {
    REXLOG_INFO("ios_metal_memory: host_us={} allocated_mib={} recommended_working_set_mib={}",
                host_us, metal->allocated_bytes >> 20, metal->recommended_working_set_bytes >> 20);
  }
  const auto* graphics = REX_INTERFACE(rex::gpu::IGraphicsResizeMemory);
  if (!graphics) return;
  const auto memory = graphics->GetResizeMemoryState();
  if (!memory.available) return;
  REXLOG_INFO("ios_vulkan_memory: host_us={} targets_mib={} retired_targets_mib={} resolves_mib={} "
              "retired_resolves_mib={} largest_resolve_mib={} resolve_limit_mib={} mailbox_mib={} "
              "retired_mailbox_mib={} retired_allocations={} submitted={} completed={} "
              "guest_frontbuffer={}x{} size_submission={}",
              host_us, memory.render_target_bytes >> 20, memory.retired_render_target_bytes >> 20,
              memory.scaled_resolve_bytes >> 20, memory.retired_scaled_resolve_bytes >> 20,
              memory.largest_active_scaled_resolve_bytes >> 20, memory.scaled_resolve_limit_bytes >> 20,
              memory.mailbox_bytes >> 20, memory.retired_mailbox_bytes >> 20,
              memory.retirement_sequence, memory.submitted_submission, memory.completed_submission,
              memory.guest_frontbuffer_width, memory.guest_frontbuffer_height,
              memory.frontbuffer_size_submission);
}

void LogView(UIView* view, unsigned depth, unsigned& remaining) {
  if (!view || !remaining || depth > 6) return;
  --remaining;
  const CGRect frame = view.frame;
  REXLOG_INFO("ios_view: depth={} view={} layer={} hidden={} alpha={} attached={} "
              "frame={},{},{}x{} scale={}", depth, NSStringFromClass(view.class).UTF8String,
              NSStringFromClass(view.layer.class).UTF8String, bool(view.hidden), double(view.alpha),
              view.window != nil, double(frame.origin.x), double(frame.origin.y),
              double(frame.size.width), double(frame.size.height), double(view.layer.contentsScale));
  for (UIView* child in view.subviews) LogView(child, depth + 1, remaining);
  if ([view.layer isKindOfClass:CAMetalLayer.class]) {
    const CGSize drawable = ((CAMetalLayer*)view.layer).drawableSize;
    REXLOG_INFO("ios_view: Metal drawable={}x{}", double(drawable.width), double(drawable.height));
  }
}
}

void StartIOSCrashLog(const std::filesystem::path& documents) {
  if (documents.empty() || g_crash_log) return;
  auto log = std::make_unique<IOSCrashLog>();
  if (!log->Open(documents / "Diagnostics")) {
    REXLOG_WARN("ios_crash_context: could not open crash-context.log");
    return;
  }
  g_crash_log = std::move(log);
  g_crash_log_registration.emplace(REX_LOGGER().AddSink(*g_crash_log));
  REXLOG_INFO("ios_crash_context: started pid={} {}", getpid(), rex::GetBuildStamp());
}

void StopIOSCrashLog() {
  if (!g_crash_log) return;
  REXLOG_INFO("ios_crash_context: title shutdown completed");
  g_crash_log_registration.reset();
  g_crash_log.reset();
}

void StartIOSInterruptionObservers() {
  auto* center = NSNotificationCenter.defaultCenter;
  g_screenshot_observer = [center
      addObserverForName:UIApplicationUserDidTakeScreenshotNotification object:nil queue:nil
      usingBlock:^(NSNotification*) {
        MarkFrameTimingDiscontinuity();
        REXLOG_INFO("ios_frame_timing: screenshot captured");
      }];
  g_audio_interruption_observer = [center
      addObserverForName:AVAudioSessionInterruptionNotification
      object:AVAudioSession.sharedInstance queue:nil usingBlock:^(NSNotification* notification) {
        NSNumber* type = notification.userInfo[AVAudioSessionInterruptionTypeKey];
        if (!type) return;
        const bool interrupted = type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan;
        {
          std::lock_guard lock(g_activation_mutex);
          g_playback_clock.SetAudioInterrupted(interrupted, IOSPlaybackClock::Clock::now());
        }
        REXLOG_INFO("ios_lifecycle: audio interrupted={}", interrupted);
      }];
}

void StopIOSInterruptionObservers() {
  auto* center = NSNotificationCenter.defaultCenter;
  if (g_screenshot_observer) [center removeObserver:g_screenshot_observer];
  if (g_audio_interruption_observer) [center removeObserver:g_audio_interruption_observer];
  g_screenshot_observer = nil;
  g_audio_interruption_observer = nil;
}

std::chrono::steady_clock::time_point IOSMenuPlaybackNow() {
  std::lock_guard lock(g_activation_mutex);
  return g_playback_clock.Now(IOSPlaybackClock::Clock::now());
}

void SetIOSApplicationActive(bool active) {
  {
    std::lock_guard lock(g_activation_mutex);
    if (g_active == active) return;
    MarkFrameTimingDiscontinuity();
    g_active = active;
    g_auto_pause.SetActive(active);
    g_playback_clock.SetApplicationActive(active, IOSPlaybackClock::Clock::now());
  }
  if (active) g_activation_changed.notify_all();
  REXLOG_INFO("ios_lifecycle: active={}", active);
}
void SetIOSInSong(bool in_song) {
  std::lock_guard lock(g_activation_mutex);
  g_auto_pause.SetInSong(in_song);
}
bool ConsumeIOSAutoPause() {
  std::lock_guard lock(g_activation_mutex);
  const bool pending = g_auto_pause.Consume();
  if (pending) REXLOG_INFO("ios_lifecycle: requesting native gameplay pause after inactivity");
  return pending;
}
void WaitForIOSForeground() {
  std::unique_lock lock(g_activation_mutex);
  g_activation_changed.wait(lock, [] { return g_active; });
}

void SetIOSFrameTimingSensitive(bool timing_sensitive) {
  g_timing_sensitive.store(timing_sensitive, std::memory_order_relaxed);
}

void SampleIOSPerformance(int requested_fps) {
  using Clock = std::chrono::steady_clock;
  using namespace std::chrono_literals;
  thread_local Clock::time_point next_poll, cpu_since;
  thread_local std::optional<CPUSeconds> previous_cpu;
  thread_local rex::gpu::PresentationState previous_frames;
  thread_local settings::DisplayMode previous_internal{};
  thread_local uint64_t swap_cursor = 0;
  thread_local unsigned observed_generation = 0;
  thread_local auto previous_thermal = NSProcessInfoThermalStateNominal;
  thread_local bool previous_low_power = false;
  thread_local int previous_requested = -1;
  thread_local bool previous_timing_sensitive = false;
  const auto now = Clock::now();
  const unsigned generation = g_activation_generation.load(std::memory_order_relaxed);
  if (generation != observed_generation) {
    observed_generation = generation;
    next_poll = {};
    cpu_since = {};
  }
  if (now < next_poll) return;
  next_poll = now + 1s;
  NSProcessInfo* process = NSProcessInfo.processInfo;
  const auto thermal = process.thermalState;
  const bool low_power = process.lowPowerModeEnabled;
  const bool timing_sensitive = g_timing_sensitive.load(std::memory_order_relaxed);
  if (thermal != previous_thermal || low_power != previous_low_power || requested_fps != previous_requested ||
      timing_sensitive != previous_timing_sensitive || cpu_since == Clock::time_point{}) {
    REXLOG_INFO("ios_power: thermal={} low_power={} timing_sensitive={} fps_limit={}",
                ThermalStateName(thermal), low_power, timing_sensitive, requested_fps);
    previous_thermal = thermal;
    previous_low_power = low_power;
    previous_requested = requested_fps;
    previous_timing_sensitive = timing_sensitive;
    cpu_since = {};
  }
  if (cpu_since != Clock::time_point{} && now - cpu_since < 10s) return;
  const auto cpu = ProcessCPUSeconds();
  const auto internal = settings::CurrentInternalRenderSize();
  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  const auto frames = presentation ? presentation->GetPresentationState() : rex::gpu::PresentationState{};
  if (cpu_since != Clock::time_point{}) {
    const uint64_t host_us = rex::diagnostics::compile_trace::Now();
    const double elapsed = std::chrono::duration<double>(now - cpu_since).count();
    const bool valid_cpu = cpu && previous_cpu;
    const double user_cores = valid_cpu ? (cpu->user - previous_cpu->user) / elapsed : -1.0;
    const double system_cores = valid_cpu ? (cpu->system - previous_cpu->system) / elapsed : -1.0;
    const bool valid_frames = presentation &&
        frames.guest_output_refresh >= previous_frames.guest_output_refresh &&
        frames.successful_ui_present >= previous_frames.successful_ui_present;
    const double guest_fps = valid_frames ? (frames.guest_output_refresh - previous_frames.guest_output_refresh) / elapsed : 0;
    const double ui_fps = valid_frames ? (frames.successful_ui_present - previous_frames.successful_ui_present) / elapsed : 0;
    const double cpu_ms_per_guest = valid_cpu && guest_fps > 0
        ? (user_cores + system_cores) * 1000.0 / guest_fps : -1.0;
    REXLOG_INFO("ios_power: sample_s={:.1f} cpu_cores={:.2f} footprint_mib={} headroom_mib={} "
                "thermal={} low_power={} timing_sensitive={} fps_limit={} guest_fps={:.2f} ui_present_fps={:.2f} "
                "host_us={} user_cpu_cores={:.2f} system_cpu_cores={:.2f} cpu_ms_per_guest={:.2f} "
                "internal_start={}x{} internal_end={}x{}",
                elapsed, valid_cpu ? user_cores + system_cores : -1.0,
                ProcessFootprint() >> 20, os_proc_available_memory() >> 20,
                ThermalStateName(thermal), low_power, timing_sensitive, requested_fps, guest_fps, ui_fps,
                host_us, user_cores, system_cores, cpu_ms_per_guest,
                previous_internal.width, previous_internal.height, internal.width, internal.height);
    const auto cadence = diag::framerate_probe::ReadIOSSwapCadence(swap_cursor, true);
    if (cadence.continuous && cadence.sample_count) {
      REXLOG_INFO("ios_guest_cadence: host_us={} continuous=true samples={} p95_ms={:.2f} "
                  "p99_ms={:.2f} max_ms={:.2f} above_33_4_ms={} above_50_ms={}",
                  host_us, cadence.sample_count, cadence.p95_ms, cadence.p99_ms,
                  cadence.longest_ms, cadence.above_33_4_ms, cadence.above_50_ms);
    } else {
      REXLOG_INFO("ios_guest_cadence: host_us={} continuous={} samples={}",
                  host_us, cadence.continuous, cadence.sample_count);
    }
    if (const auto* audio = REX_INTERFACE(rex::apu::IAudioSystem)) {
      const auto stats = audio->GetStats();
      REXLOG_INFO("ios_audio: host_us={} open_streams={} queued_frames={} underruns_total={} "
                  "queue_latency_us={}", host_us, stats.open_streams, stats.queued_frames,
                  stats.underruns, stats.latency_us);
    }
    LogIOSGraphicsSample(host_us);
  } else {
    swap_cursor = diag::framerate_probe::IOSGuestPresentSequence();
  }
  previous_cpu = cpu;
  previous_frames = frames;
  previous_internal = internal;
  cpu_since = now;
}

void LogIOSPresentationState() {
  @autoreleasepool {
    REXLOG_INFO("ios_view: application_state={}", long(UIApplication.sharedApplication.applicationState));
    unsigned remaining = 32;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
      if (![scene isKindOfClass:UIWindowScene.class]) continue;
      for (UIWindow* window in ((UIWindowScene*)scene).windows) LogView(window, 0, remaining);
    }
  }
}

IOSRefreshRateHint::~IOSRefreshRateHint() {
  InvalidateRefreshHint(display_link_);
}

void IOSRefreshRateHint::Update(void* native_window, int fps_limit) {
  @autoreleasepool {
    UIWindow* window = (__bridge UIWindow*)native_window;
    UIScreen* screen = window.windowScene.screen;
    const auto identity = (__bridge const void*)screen;
    const int maximum = int(screen.maximumFramesPerSecond);
    const int preferred = fps_limit > 0 ? std::min(fps_limit, maximum) : maximum;
    if (identity == screen_ && preferred == preferred_) return;
    screen_ = identity;
    preferred_ = preferred;
    InvalidateRefreshHint(std::exchange(display_link_, nullptr));
    // At 30/60 FPS and on 60 Hz panels, use the system's normal display cadence.
    if (preferred > 60) {
      RBBLitzRefreshHintTarget* target = [RBBLitzRefreshHintTarget new];
      CADisplayLink* link = [screen displayLinkWithTarget:target selector:@selector(displayTick:)];
      link.preferredFrameRateRange = CAFrameRateRangeMake(60, preferred, preferred);
      [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
      display_link_ = (__bridge_retained void*)link;
    }
    if (screen)
      REXLOG_INFO("ios_display: maximum refresh={} Hz, high refresh request={} Hz",
                  maximum, display_link_ ? preferred : 0);
  }
}

std::filesystem::path PrepareIOSDocuments() {
  @autoreleasepool {
    NSURL* documents = [NSFileManager.defaultManager
        URLForDirectory:NSDocumentDirectory inDomain:NSUserDomainMask
        appropriateForURL:nil create:YES error:nil];
    if (!documents)
      throw std::runtime_error("Could not locate the iOS Documents directory");
    const std::filesystem::path root(documents.fileSystemRepresentation);
    rb_blitz::fs::PrepareIOSDocumentsFolders(root);
    return root;
  }
}

std::vector<std::string> IOSCommandLineArguments() {
  @autoreleasepool {
    std::vector<std::string> result;
    for (NSString* argument in NSProcessInfo.processInfo.arguments)
      result.emplace_back(argument.UTF8String);
    return result;
  }
}
}  // namespace rb_blitz::platform
