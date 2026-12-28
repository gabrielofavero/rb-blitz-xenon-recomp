// SPDX-License-Identifier: BSD-3-Clause
#include "gpu/xenos/vulkan/async_pipeline_state.h"
#include "rex_test.h"

#include <atomic>
#include <cstdint>
#include <future>
#include <thread>

namespace {
using namespace rex::gpu::vulkan::detail;
struct Pipeline {
  std::atomic<uint64_t> pipeline{0};
  std::atomic<bool> is_placeholder{true};
  std::atomic<bool> real_pipeline_failed{false};
};

REX_TEST_CASE("null pending pipeline failure permits the next demand to retry",
              "[gpu][async_pipeline_state]") {
  Pipeline pipeline;
  CHECK(GetMissingPipelineAction(true, true, true) == MissingPipelineAction::kPending);
  FailAsyncPipelineCreation(pipeline);
  CHECK(pipeline.pipeline.load() == 0);
  CHECK_FALSE(pipeline.is_placeholder.load());
  CHECK(pipeline.real_pipeline_failed.load());
  CHECK(GetMissingPipelineAction(pipeline.is_placeholder.load(), true, true) ==
        MissingPipelineAction::kQueue);
  CHECK(GetMissingPipelineAction(pipeline.is_placeholder.load(), false, true) ==
        MissingPipelineAction::kCreate);
}

REX_TEST_CASE("failed replacement preserves a usable placeholder but ends pending state",
              "[gpu][async_pipeline_state]") {
  Pipeline pipeline;
  pipeline.pipeline = 42;
  FailAsyncPipelineCreation(pipeline);
  CHECK(pipeline.pipeline.load() == 42);
  CHECK_FALSE(pipeline.is_placeholder.load());
  CHECK(pipeline.real_pipeline_failed.load());
}

REX_TEST_CASE("disabling asynchronous compilation cannot duplicate an active driver call",
              "[gpu][async_pipeline_state]") {
  Pipeline pipeline;
  std::promise<void> started, release;
  auto gate = release.get_future();
  std::thread worker([&] {
    started.set_value();
    gate.wait();
    FailAsyncPipelineCreation(pipeline);
  });
  started.get_future().wait();
  const auto pending = pipeline.is_placeholder.load(std::memory_order_acquire);
  CHECK(GetMissingPipelineAction(pending, true, true) == MissingPipelineAction::kPending);
  CHECK(GetMissingPipelineAction(pending, false, true) == MissingPipelineAction::kPending);
  CHECK(ShouldSkipPendingPipeline(pending, false, true));
  // An existing non-null placeholder keeps the established synchronous fallback.
  CHECK_FALSE(ShouldSkipPendingPipeline(pending, false, false));
  release.set_value();
  worker.join();
  CHECK_FALSE(pipeline.is_placeholder.load(std::memory_order_acquire));
  CHECK_FALSE(ShouldSkipPendingPipeline(false, false, true));
}

REX_TEST_CASE("cancelled preload entries follow the current demand setting",
              "[gpu][async_pipeline_state]") {
  CHECK(GetMissingPipelineAction(false, true, true) == MissingPipelineAction::kQueue);
  CHECK(GetMissingPipelineAction(false, false, true) == MissingPipelineAction::kCreate);
  CHECK(GetMissingPipelineAction(false, true, false) == MissingPipelineAction::kCreate);
}
REX_TEST_CASE("required completion ignores queued and running optional pipelines",
              "[gpu][async_pipeline_state]") {
  CHECK_FALSE(HasRequiredPipelineCreation(0, 0, 0));
  CHECK(HasRequiredPipelineCreation(1, 0, 0));
  CHECK(HasRequiredPipelineCreation(0, 1, 0));
  CHECK_FALSE(HasRequiredPipelineCreation(3, 2, 5));
  CHECK(HasRequiredPipelineCreation(3, 2, 4));
  CHECK(HasRequiredPipelineCreation(2, 3, 4));
  // The required worker finishes while optional workers and queued jobs remain.
  CHECK_FALSE(HasRequiredPipelineCreation(2, 2, 4));
}

REX_TEST_CASE("required pipeline work and live demand precede catalogue warmup",
              "[gpu][async_pipeline_state]") {
  const PipelineCreationPriority required_low{0, false, false, 0};
  const PipelineCreationPriority required_high{3, false, false, 0};
  const PipelineCreationPriority demand{0, true, false, 0};
  const PipelineCreationPriority warmup_first{0, true, true, 1};
  const PipelineCreationPriority warmup_second{0, true, true, 2};
  CHECK(IsLowerPipelineCreationPriority(required_low, required_high));
  CHECK(IsLowerPipelineCreationPriority(demand, required_low));
  CHECK_FALSE(IsLowerPipelineCreationPriority(required_low, demand));
  CHECK(IsLowerPipelineCreationPriority(warmup_first, demand));
  CHECK_FALSE(IsLowerPipelineCreationPriority(demand, warmup_first));
  CHECK(IsLowerPipelineCreationPriority(warmup_second, warmup_first));
  CHECK_FALSE(IsLowerPipelineCreationPriority(warmup_first, warmup_second));
  CHECK_FALSE(IsLowerPipelineCreationPriority(warmup_first, warmup_first));
}
REX_TEST_CASE("optional warmup only defers for recent audio queue pressure",
              "[gpu][async_pipeline_state]") {
  CHECK_FALSE(HasRecentAudioQueuePressure(0, 200000));
  CHECK_FALSE(HasRecentAudioQueuePressure(-1, 200000));
  CHECK_FALSE(HasRecentAudioQueuePressure(200001, 200000));
  CHECK(HasRecentAudioQueuePressure(200000, 200000));
  CHECK(HasRecentAudioQueuePressure(199999, 200000));
  CHECK(HasRecentAudioQueuePressure(100001, 200000));
  CHECK_FALSE(HasRecentAudioQueuePressure(100000, 200000));
  CHECK_FALSE(HasRecentAudioQueuePressure(99999, 200000));
}
}  // namespace
