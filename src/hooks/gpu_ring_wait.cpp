// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/gpu_ring_wait.h"

#include <chrono>

#include <rex/diagnostics/compile_trace.h>
#include <rex/gpu/xenos_event_write_wait.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/platform/thread.h>
#include <rex/ppc/hook.h>

#include "settings/runtime_settings.h"

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
#include <Windows.h>
#endif

REX_EXTERN(__imp__sub_82511D80);

namespace {

using rb_blitz::gpu_ring_wait::PollBackoff;
using rb_blitz::gpu_ring_wait::kRingWaitReturnAddress;
using namespace std::chrono_literals;

rex::Setting<bool> pace_gpu_ring_wait{
    &rb_blitz::settings::TitleSettingOwner("blitz.performance"), "pace_gpu_ring_wait", false,
    "Pace repeated waits for the guest GPU command ring", rex::kRestart};

rex::Setting<bool> event_gpu_ring_wait{
    &rb_blitz::settings::TitleSettingOwner("blitz.performance"), "event_gpu_ring_wait", false,
    "Wake paced GPU ring waits from guest event writes", rex::kRestart};

bool use_event_waits = false;

#if !defined(RB_BLITZ_XBOX_UWP)
constexpr auto kPause = 64us;
#endif

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
class PollTimer {
 public:
  PollTimer()
      : timer_(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_MODIFY_STATE | SYNCHRONIZE)) {}
  ~PollTimer() {
    if (timer_) {
      CloseHandle(timer_);
    }
  }
  PollTimer(const PollTimer&) = delete;
  PollTimer& operator=(const PollTimer&) = delete;

  bool Wait() const {
    LARGE_INTEGER due;
    due.QuadPart = -kPause.count() * 10;
    return timer_ && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE) &&
           WaitForSingleObject(timer_, 1) == WAIT_OBJECT_0;
  }

 private:
  HANDLE timer_;
};
#endif

void PausePoll() {
#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
  // The SDK's precise SleepFor spins for durations below 250 us on Windows.
  // Use the waitable timer without a busy-spin tail for these repeated polls.
  thread_local PollTimer timer;
  if (!timer.Wait()) {
    rex::platform::MaybeYield();
  }
#elif !defined(_WIN32)
  rex::platform::SleepFor(kPause);
#else
  rex::platform::MaybeYield();
#endif
}

uint32_t ReadGuestWord(uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(rex::memory::GuestPtr(base, address));
}

}  // namespace

void rb_blitz::gpu_ring_wait::ConfigureEventWaits() {
  use_event_waits = pace_gpu_ring_wait.Get() && event_gpu_ring_wait.Get();
  if (use_event_waits) {
    rex::gpu::EnableXenosEventWriteWaits();
  }
}

REX_HOOK_RAW(sub_82511D80) {
  // The same watchdog is used by unrelated waits. Pace the verified ring-space
  // caller after the watchdog has run and only when it asks to continue.
  if (static_cast<uint32_t>(ctx.lr) != kRingWaitReturnAddress) {
    return __imp__sub_82511D80(ctx, base);
  }
  static const bool enabled = pace_gpu_ring_wait.Get();
  if (!enabled) {
    return __imp__sub_82511D80(ctx, base);
  }

  const uint32_t wait = ctx.r3.u32;
  __imp__sub_82511D80(ctx, base);

  thread_local PollBackoff backoff;
  if (ctx.r3.u32 == 0) {
    backoff.Reset();
    return;
  }
  const uint32_t device = ReadGuestWord(base, wait);
  constexpr uint32_t kReadCursorPointerOffset = 11024;
  const uint32_t cursor_address = ReadGuestWord(base, device + kReadCursorPointerOffset);
  const auto* cursor_word = rex::memory::GuestPtr<const rex::be_u32*>(base, cursor_address);
  const uint32_t cursor = cursor_word->Load(std::memory_order_acquire);
  if (!backoff.ShouldPause(wait, cursor_address, cursor)) {
    return;
  }

  namespace trace = rex::diagnostics::compile_trace;
  thread_local bool logged_active_song = false;
  if (!logged_active_song && trace::Enabled() && trace::CurrentPhase() == trace::Phase::kActiveSong) {
    logged_active_song = true;
    REXLOG_INFO("ring_wait_pacing: paced a repeated GPU ring wait during gameplay");
  }
  if (use_event_waits) {
    if (const auto address = rb_blitz::gpu_ring_wait::EventWritePhysicalAddress(cursor_address)) {
      const auto result = rex::gpu::WaitForXenosEventWrite(*address, *cursor_word, cursor);
      thread_local bool logged_event_wake = false;
      if (result == rex::gpu::XenosEventWriteWaitResult::kSignaled && !logged_event_wake &&
          trace::Enabled() && trace::CurrentPhase() == trace::Phase::kActiveSong) {
        logged_event_wake = true;
        REXLOG_INFO("ring_event_wait: observed a shader event wake during gameplay");
      }
      if (result != rex::gpu::XenosEventWriteWaitResult::kUnsupported) {
        return;
      }
    }
  }
  PausePoll();
}
