// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_runtime.h"
#include "platform/ios_auto_pause.h"
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string_view>
#include <sys/resource.h>
#include <mach/mach.h>
#include <os/proc.h>
#include "fs/ios_documents.h"
#include <rex/gpu/graphics_presentation.h>
#include <rex/logging/log_category.h>
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>

namespace rb_blitz::platform {
namespace {
std::mutex g_activation_mutex;
std::condition_variable g_activation_changed;
bool g_active = true;
IOSAutoPause g_auto_pause;
std::atomic<bool> g_timing_sensitive{false};
std::atomic<unsigned> g_activation_generation{0};

std::string_view ThermalStateName(NSProcessInfoThermalState state) {
  switch (state) {
    case NSProcessInfoThermalStateNominal: return "nominal";
    case NSProcessInfoThermalStateFair: return "fair";
    case NSProcessInfoThermalStateSerious: return "serious";
    case NSProcessInfoThermalStateCritical: return "critical";
  }
  return "unknown";
}

std::optional<double> ProcessCPUSeconds() {
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0) return {};
  return double(usage.ru_utime.tv_sec) + double(usage.ru_stime.tv_sec) +
      (double(usage.ru_utime.tv_usec) + double(usage.ru_stime.tv_usec)) / 1'000'000.0;
}

uint64_t ProcessFootprint() {
  task_vm_info_data_t info{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
      KERN_SUCCESS || count < TASK_VM_INFO_REV1_COUNT) return 0;
  return info.phys_footprint;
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

void SetIOSApplicationActive(bool active) {
  {
    std::lock_guard lock(g_activation_mutex);
    if (g_active != active) g_activation_generation.fetch_add(1, std::memory_order_relaxed);
    g_active = active;
    g_auto_pause.SetActive(active);
  }
  if (active) g_activation_changed.notify_all();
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
  thread_local std::optional<double> previous_cpu;
  thread_local rex::gpu::PresentationState previous_frames;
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
  const auto* presentation = REX_INTERFACE(rex::gpu::IGraphicsPresentation);
  const auto frames = presentation ? presentation->GetPresentationState() : rex::gpu::PresentationState{};
  if (cpu && previous_cpu && cpu_since != Clock::time_point{}) {
    const double elapsed = std::chrono::duration<double>(now - cpu_since).count();
    const bool valid_frames = presentation && frames.guest_output_refresh >= previous_frames.guest_output_refresh &&
        frames.successful_ui_present >= previous_frames.successful_ui_present;
    const double guest_fps = valid_frames ? (frames.guest_output_refresh - previous_frames.guest_output_refresh) / elapsed : 0;
    const double ui_fps = valid_frames ? (frames.successful_ui_present - previous_frames.successful_ui_present) / elapsed : 0;
    REXLOG_INFO("ios_power: sample_s={:.1f} cpu_cores={:.2f} footprint_mib={} headroom_mib={} "
                "thermal={} low_power={} timing_sensitive={} fps_limit={} guest_fps={:.2f} ui_present_fps={:.2f}",
                elapsed, (*cpu - *previous_cpu) / elapsed,
                ProcessFootprint() >> 20, os_proc_available_memory() >> 20,
                ThermalStateName(thermal), low_power, timing_sensitive, requested_fps, guest_fps, ui_fps);
  }
  previous_cpu = cpu;
  previous_frames = frames;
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

bool ApplyIOSOrientation(void* native_window, bool portrait) {
  @autoreleasepool {
    UIWindow* window = (__bridge UIWindow*)native_window;
    if (!window || !window.rootViewController) return false;
    if (@available(iOS 16.0, *)) {
      [window.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
      if (!window.windowScene) return false;
      const auto mask = portrait ? UIInterfaceOrientationMaskPortrait : UIInterfaceOrientationMaskLandscape;
      auto* preferences = [[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:mask];
      [window.windowScene requestGeometryUpdateWithPreferences:preferences errorHandler:^(NSError* error) {
        REXLOG_WARN("ios_orientation: geometry request refused: {}", error.localizedDescription.UTF8String);
      }];
    } else {
      [UIViewController attemptRotationToDeviceOrientation];
    }
    return true;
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
