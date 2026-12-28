// SPDX-License-Identifier: BSD-3-Clause
#include <rex/gpu/xenos_event_write_wait.h>

#include <atomic>
#include <mutex>

#include <rex/platform/sync.h>
#include <rex/utility.h>

namespace rex::gpu {
namespace {

struct Waiter {
  u32 physical_address;
  platform::Event* event;
  Waiter* next;
};

std::atomic<bool> enabled{false};
std::mutex waiters_mutex;
Waiter* waiters = nullptr;

}  // namespace

void EnableXenosEventWriteWaits() {
  enabled.store(true, std::memory_order_release);
}

XenosEventWriteWaitResult WaitForXenosEventWrite(
    u32 physical_address, const be_u32& observed_word, u32 previous,
    std::chrono::milliseconds timeout) {
  using Result = XenosEventWriteWaitResult;
  if (!enabled.load(std::memory_order_acquire) || physical_address > 0x1FFFFFFCu ||
      (physical_address & 3u) || timeout <= std::chrono::milliseconds::zero()) {
    return Result::kUnsupported;
  }

  thread_local auto event = platform::Event::CreateAutoResetEvent(false);
  if (!event) {
    return Result::kUnsupported;
  }

  Waiter waiter{physical_address, event.get(), nullptr};
  bool linked = false;
  const ScopeGuard unlink([&] {
    if (!linked) return;
    std::lock_guard lock(waiters_mutex);
    auto** entry = &waiters;
    while (*entry != &waiter) {
      entry = &(*entry)->next;
    }
    *entry = waiter.next;
  });
  {
    std::lock_guard lock(waiters_mutex);
    if (observed_word.Load(std::memory_order_acquire) != previous) {
      return Result::kAlreadyChanged;
    }
    event->Reset();
    waiter.next = waiters;
    waiters = &waiter;
    linked = true;
  }

  using Clock = std::chrono::steady_clock;
  const auto deadline = Clock::now() + timeout;
  auto remaining = timeout;
  do {
    const auto result = platform::Wait(event.get(), false, remaining);
    if (result == platform::WaitResult::kTimeout) {
      return Result::kTimeout;
    }
    if (result != platform::WaitResult::kSuccess) {
      return Result::kUnsupported;
    }
    if (observed_word.Load(std::memory_order_acquire) != previous) {
      return Result::kSignaled;
    }
    // A same-value write or a different title with this physical address may
    // signal the event. Only the actual observed guest word completes a wait.
    remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
  } while (remaining > std::chrono::milliseconds::zero());
  return Result::kTimeout;
}

bool NotifyXenosEventWrite(u32 physical_address) {
  if (!enabled.load(std::memory_order_acquire)) {
    return false;
  }
  std::lock_guard lock(waiters_mutex);
  bool matched = false;
  for (auto* waiter = waiters; waiter; waiter = waiter->next) {
    if (waiter->physical_address == physical_address) {
      waiter->event->Set();
      matched = true;
    }
  }
  return matched;
}

}  // namespace rex::gpu
