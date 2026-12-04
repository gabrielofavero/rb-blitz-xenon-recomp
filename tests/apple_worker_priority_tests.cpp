// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include <array>
#include <future>
#include <pthread.h>
#include <utility>
#include <rex/platform/thread.h>
#include <rex/platform/sync.h>

int main() {
  using namespace rb_blitz::test;
  using rex::platform::ThreadPriority;
  constexpr std::array expected_priorities{
      std::pair{ThreadPriority::kLowest, QOS_CLASS_BACKGROUND},
      std::pair{ThreadPriority::kBelowNormal, QOS_CLASS_UTILITY},
      std::pair{ThreadPriority::kNormal, QOS_CLASS_DEFAULT},
      std::pair{ThreadPriority::kAboveNormal, QOS_CLASS_USER_INITIATED},
      std::pair{ThreadPriority::kHighest, QOS_CLASS_USER_INTERACTIVE},
  };
  BeginCase("Apple workers receive their requested QoS before executing work");
  for (auto [priority, expected_qos] : expected_priorities) {
    std::promise<qos_class_t> result;
    auto done = result.get_future();
    auto thread = rex::platform::Thread::Create({.initial_priority = priority}, [&] {
      qos_class_t qos = QOS_CLASS_UNSPECIFIED;
      int relative = 0;
      pthread_get_qos_class_np(pthread_self(), &qos, &relative);
      result.set_value(qos);
    });
    CHECK_TRUE(thread != nullptr);
    if (!thread) continue;
    CHECK_EQ(done.get(), expected_qos);
    CHECK_TRUE(rex::platform::Wait(thread.get(), false, std::chrono::seconds(2)) ==
               rex::platform::WaitResult::kSuccess);
  }
  return Finish();
}
