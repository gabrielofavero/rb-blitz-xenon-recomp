// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_render_budget.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <dispatch/dispatch.h>
#include <os/proc.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace rb_blitz::platform {
namespace {
id<MTLDevice> RenderDevice() {
  static id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  return device;
}

uint64_t MeasureCopyThroughput(id<MTLDevice> device) {
  constexpr NSUInteger kBufferBytes = 8 * 1024 * 1024;
  constexpr unsigned kCopies = 4;
  id<MTLCommandQueue> queue = [device newCommandQueue];
  id<MTLBuffer> a = [device newBufferWithLength:kBufferBytes options:MTLResourceStorageModePrivate];
  id<MTLBuffer> b = [device newBufferWithLength:kBufferBytes options:MTLResourceStorageModePrivate];
  if (!queue || !a || !b) return 0;

  // Initialize the private buffers and warm up the blit path before timing.
  // Use GPU timestamps so queue and CPU scheduling delays do not set the tier.
  const auto deadline = dispatch_time(DISPATCH_TIME_NOW, 250 * NSEC_PER_MSEC);
  uint64_t slowest = std::numeric_limits<uint64_t>::max();
  for (unsigned sample = 0; sample < 4; ++sample) {
    id<MTLCommandBuffer> command = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [command blitCommandEncoder];
    if (!blit) return 0;
    if (sample == 0) {
      [blit fillBuffer:a range:NSMakeRange(0, kBufferBytes) value:0x53];
      [blit fillBuffer:b range:NSMakeRange(0, kBufferBytes) value:0xAD];
    }
    for (unsigned i = 0; i < kCopies; ++i) {
      id<MTLBuffer> source = i % 2 ? b : a;
      id<MTLBuffer> target = i % 2 ? a : b;
      [blit copyFromBuffer:source sourceOffset:0 toBuffer:target destinationOffset:0 size:kBufferBytes];
    }
    [blit endEncoding];
    dispatch_semaphore_t complete = dispatch_semaphore_create(0);
    [command addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(complete); }];
    [command commit];
    if (dispatch_semaphore_wait(complete, deadline) != 0 ||
        command.status != MTLCommandBufferStatusCompleted) return 0;
    if (sample == 0) continue;
    const double seconds = command.GPUEndTime - command.GPUStartTime;
    if (!std::isfinite(seconds) || seconds < 0.00001 || command.GPUStartTime <= 0) return 0;
    const auto bytes_per_second = static_cast<uint64_t>(2.0 * kCopies * kBufferBytes / seconds);
    slowest = std::min(slowest, bytes_per_second);
  }
  return slowest;
}
}  // namespace

std::optional<IOSMetalMemoryUsage> ReadIOSMetalMemory() {
  if (id<MTLDevice> device = RenderDevice()) {
    return IOSMetalMemoryUsage{device.currentAllocatedSize, device.recommendedMaxWorkingSetSize};
  }
  return {};
}

settings::MobileRenderBudget IOSRenderBudget(bool measure_throughput) {
  @autoreleasepool {
    settings::MobileRenderBudget budget;
    budget.app_headroom_bytes = os_proc_available_memory();
    budget.physical_memory_bytes = NSProcessInfo.processInfo.physicalMemory;
    const auto thermal = NSProcessInfo.processInfo.thermalState;
    budget.thermal_limited = thermal >= NSProcessInfoThermalStateSerious;
    budget.thermal_critical = thermal >= NSProcessInfoThermalStateCritical;
    id<MTLDevice> device = RenderDevice();
    if (!device) return budget;

    budget.gpu_max_buffer_bytes = device.maxBufferLength;
    const uint64_t limit = device.recommendedMaxWorkingSetSize;
    const uint64_t allocated = device.currentAllocatedSize;
    if (limit > allocated) budget.gpu_headroom_bytes = limit - allocated;
    constexpr uint64_t kCalibrationHeadroom = 128 * 1024 * 1024;
    if (measure_throughput && !budget.thermal_limited &&
        budget.app_headroom_bytes >= kCalibrationHeadroom &&
        budget.gpu_headroom_bytes >= kCalibrationHeadroom) {
      budget.gpu_bytes_per_second = MeasureCopyThroughput(device);
    }
    return budget;
  }
}
}  // namespace rb_blitz::platform
