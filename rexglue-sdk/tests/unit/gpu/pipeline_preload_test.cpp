// SPDX-License-Identifier: GPL-2.0-only
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include "rex_test.h"
#define CHECK_EQ(actual, expected) CHECK((actual) == (expected))

#include <rex/gpu/pipeline_preload.h>

namespace {

using rex::gpu::PipelinePreloadTracker;
using rex::gpu::PreloadCreationThreadCount;

using Clock = std::chrono::steady_clock;

uint64_t MillisecondsSince(Clock::time_point begin) {
  return uint64_t(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count());
}

// The one-entry / large-pool shapes that the old D3D12 growth loop could not
// express: `while (size < original_count)` never grew the pool, and the blocking
// wait lived inside the branch that required growth.
void TestCreationThreadCount() {
  INFO("worker count: one entry or a full pool asks for no new worker");
  CHECK_EQ(PreloadCreationThreadCount(0, 8, 0), 0);
  CHECK_EQ(PreloadCreationThreadCount(1, 8, 0), 0);
  CHECK_EQ(PreloadCreationThreadCount(1, 8, 3), 3);
  CHECK_EQ(PreloadCreationThreadCount(2, 2, 0), 1);
  // An unknown core count is treated as one processor, so the calling thread
  // does the work and no worker is asked for.
  CHECK_EQ(PreloadCreationThreadCount(3, 0, 0), 0);

  INFO("worker count: a burst grows to one worker fewer than the cores");
  CHECK_EQ(PreloadCreationThreadCount(100, 8, 0), 7);
  CHECK_EQ(PreloadCreationThreadCount(100, 8, 3), 7);
  CHECK_EQ(PreloadCreationThreadCount(100, 1, 0), 0);
  CHECK_EQ(PreloadCreationThreadCount(100, 1, 2), 2);
}

void TestEmptyAndSynchronous() {
  INFO("an empty preload is finished but not completion");
  {
    PipelinePreloadTracker tracker;
    const auto result = tracker.WaitUntilFinished();
    CHECK_EQ(result.required, 0);
    CHECK_EQ(result.succeeded, 0);
    CHECK_FALSE(result.HasWork());
    CHECK(result.Finished());
    CHECK_FALSE(result.Complete());
  }

  INFO("synchronous creation resolves without a worker");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(11));
    tracker.Succeed(11);
    const auto result = tracker.WaitUntilFinished();
    CHECK_EQ(result.required, 1);
    CHECK_EQ(result.succeeded, 1);
    CHECK_EQ(result.queued, 0);
    CHECK_EQ(result.running, 0);
    CHECK(result.Finished());
    CHECK(result.Complete());
  }

  INFO("queued and running entries are not ready");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(1));
    CHECK(tracker.Register(2));
    tracker.BeginWork(2);
    const auto snapshot = tracker.Read();
    CHECK_EQ(snapshot.required, 2);
    CHECK_EQ(snapshot.queued, 1);
    CHECK_EQ(snapshot.running, 1);
    CHECK_EQ(snapshot.succeeded, 0);
    CHECK_FALSE(snapshot.Finished());
    CHECK_FALSE(snapshot.Complete());
    CHECK_EQ(tracker.UnfinishedCount(), 2);
    tracker.Succeed(2);
    tracker.Fail(1);
    const auto finished = tracker.WaitUntilFinished();
    CHECK(finished.Finished());
    CHECK_FALSE(finished.Complete());
    CHECK_EQ(finished.failed, 1);
  }
}

void TestDelayedWorker() {
  INFO("a delayed worker: the barrier cannot return before it finishes");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(7));
    const Clock::time_point begin = Clock::now();
    std::thread worker([&tracker]() {
      tracker.BeginWork(7);
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      tracker.Succeed(7);
    });
    const auto result = tracker.WaitUntilFinished();
    const uint64_t waited_ms = MillisecondsSince(begin);
    worker.join();
    CHECK(waited_ms >= 150);
    CHECK_EQ(result.required, 1);
    CHECK_EQ(result.succeeded, 1);
    CHECK(result.Complete());
  }
}

void TestMultiWorker() {
  INFO("four workers resolve one hundred entries");
  {
    PipelinePreloadTracker tracker;
    for (uint64_t identity = 0; identity < 100; ++identity) {
      CHECK(tracker.Register(identity));
    }
    std::vector<std::thread> workers;
    for (uint64_t slot = 0; slot < 4; ++slot) {
      workers.emplace_back([&tracker, slot]() {
        for (uint64_t identity = slot; identity < 100; identity += 4) {
          tracker.BeginWork(identity);
          if (identity % 10 == 0) {
            tracker.Fail(identity);
          } else {
            tracker.Succeed(identity);
          }
        }
      });
    }
    for (std::thread& worker : workers) {
      worker.join();
    }
    const auto result = tracker.WaitUntilFinished();
    CHECK_EQ(result.required, 100);
    CHECK_EQ(result.succeeded, 90);
    CHECK_EQ(result.failed, 10);
    CHECK_EQ(result.queued, 0);
    CHECK_EQ(result.running, 0);
    CHECK(result.Finished());
    CHECK_FALSE(result.Complete());
  }
}

void TestFailuresMissingAndDuplicates() {
  INFO("failure and missing data are not readiness");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(1));
    CHECK(tracker.Register(2));
    tracker.BeginWork(1);
    tracker.Fail(1);
    tracker.Miss(2);
    const auto result = tracker.WaitUntilFinished();
    CHECK_EQ(result.required, 2);
    CHECK_EQ(result.succeeded, 0);
    CHECK_EQ(result.failed, 1);
    CHECK_EQ(result.missing, 1);
    CHECK(result.Finished());
    CHECK_FALSE(result.Complete());
  }

  INFO("a duplicate request is refused, not required twice");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(5));
    CHECK_FALSE(tracker.Register(5));
    tracker.Succeed(5);
    const auto result = tracker.WaitUntilFinished();
    CHECK_EQ(result.required, 1);
    CHECK_EQ(result.succeeded, 1);
    CHECK_EQ(result.duplicates, 1);
    CHECK(result.Complete());
  }

  INFO("terminal states are final and unknown identities are ignored");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(3));
    tracker.BeginWork(3);
    tracker.Succeed(3);
    tracker.Fail(3);
    tracker.Miss(3);
    tracker.BeginWork(99);
    tracker.Succeed(99);
    const auto result = tracker.Read();
    CHECK_EQ(result.required, 1);
    CHECK_EQ(result.succeeded, 1);
    CHECK_EQ(result.failed, 0);
    CHECK_EQ(result.missing, 0);
    CHECK(result.Complete());

    // A failure arriving after a success cannot downgrade it, and a success
    // cannot resolve a failed entry either.
    CHECK(tracker.Register(4));
    tracker.BeginWork(4);
    tracker.Fail(4);
    tracker.Succeed(4);
    const auto failed = tracker.Read();
    CHECK_EQ(failed.failed, 1);
    CHECK_EQ(failed.succeeded, 1);
    CHECK_FALSE(failed.Complete());
  }
}

void TestShutdownReleasesWaiters() {
  INFO("shutdown: a reset releases a waiting barrier");
  {
    PipelinePreloadTracker tracker;
    CHECK(tracker.Register(1));
    tracker.BeginWork(1);
    std::atomic<bool> returned{false};
    std::thread waiter([&tracker, &returned]() {
      tracker.WaitUntilFinished();
      returned.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK_FALSE(returned.load());
    tracker.Reset();
    waiter.join();
    CHECK(returned.load());
    const auto after = tracker.Read();
    CHECK_EQ(after.required, 0);
    CHECK_FALSE(after.HasWork());
  }
}

}  // namespace

REX_TEST_CASE("Pipeline preload: creation thread count", "[gpu][preparation]") {
  TestCreationThreadCount();
}

REX_TEST_CASE("Pipeline preload: empty and synchronous", "[gpu][preparation]") {
  TestEmptyAndSynchronous();
}

REX_TEST_CASE("Pipeline preload: delayed worker", "[gpu][preparation]") {
  TestDelayedWorker();
}

REX_TEST_CASE("Pipeline preload: multi worker", "[gpu][preparation]") {
  TestMultiWorker();
}

REX_TEST_CASE("Pipeline preload: failures missing and duplicates", "[gpu][preparation]") {
  TestFailuresMissingAndDuplicates();
}

REX_TEST_CASE("Pipeline preload: shutdown releases waiters", "[gpu][preparation]") {
  TestShutdownReleasesWaiters();
}
