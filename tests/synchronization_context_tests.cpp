#include <atomic>
#include <chrono>
#include <future>
#include <gtest/gtest.h>
#include <thread>

#include "../src/game/etj_synchronization_context.h"

namespace ETJump {
namespace {
class EmptyResult : public SynchronizationContext::ResultBase {};

SynchronizationContext::TaskFn countingTask(std::atomic<int32_t> &counter) {
  return [&counter] {
    ++counter;
    return std::make_unique<EmptyResult>();
  };
}

void ignoreResult(std::unique_ptr<SynchronizationContext::ResultBase>) {}

void ignoreError(const std::runtime_error &) {}

// occupies the single worker until 'release' is fulfilled,
// so the tasks posted after it stay queued
void postBlockingTask(SynchronizationContext &sc, std::promise<void> &started, std::shared_future<void> release) {
  sc.postTask(
    [&started, release] {
      started.set_value();
      release.wait();
      return std::make_unique<EmptyResult>();
    },
    ignoreResult, ignoreError);
}
} // namespace

TEST(SynchronizationContextTests, StopWorkerThreads_RunPendingRunsQueuedTasks) {
  SynchronizationContext sc;
  std::atomic<int32_t> counter{0};
  std::promise<void> started;
  std::promise<void> release;

  sc.startWorkerThreads(1);
  postBlockingTask(sc, started, release.get_future().share());
  started.get_future().wait();

  for (int32_t i = 0; i < 3; i++) {
    sc.postTask(countingTask(counter), ignoreResult, ignoreError);
  }

  // released only once the stop below has been requested,
  // so the queued tasks have to be run by the stopping worker
  std::thread releaser([&release] {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    release.set_value();
  });

  sc.stopWorkerThreads(SynchronizationContext::PendingTasks::Run);
  releaser.join();

  EXPECT_EQ(counter, 3);
}

TEST(SynchronizationContextTests, StopWorkerThreads_CanRestartAfterStop) {
  SynchronizationContext sc;
  std::atomic<int32_t> counter{0};

  for (int32_t i = 0; i < 3; i++) {
    sc.startWorkerThreads(1);
    sc.postTask(countingTask(counter), ignoreResult, ignoreError);
    sc.stopWorkerThreads(SynchronizationContext::PendingTasks::Run);
  }

  // a second stop without a start in between is harmless
  sc.stopWorkerThreads();

  EXPECT_EQ(counter, 3);
}
} // namespace ETJump
