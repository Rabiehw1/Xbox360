// Standalone Windows test: c++ -std=c++20 -Isrc tools/dispatch_barrier_test.cc
#include "xenia/kernel/dispatch_barrier.h"

#include "xenia/base/snapshot_gate.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace std::chrono_literals;
using xe::kernel::DispatchBarrier;

static void Check(bool ok) {
  if (!ok) std::abort();
}

int main() {
  {
    xe::SnapshotGate::Activity posted;
    xe::SnapshotGate::Activity nested;
    Check(!xe::SnapshotGate::Stop{});
  }
  std::atomic<unsigned> starting{0}, finished{0};
  std::array<std::thread, 8> workers;
  {
    xe::SnapshotGate::Stop frozen;
    Check(bool(frozen));
    Check(!xe::SnapshotGate::Stop{});
    for (auto& w : workers) w = std::thread([&] {
      ++starting;
      xe::SnapshotGate::Activity activity;
      ++finished;
    });
    while (starting != workers.size()) std::this_thread::yield();
    std::this_thread::sleep_for(10ms);
    Check(!finished);
  }
  for (auto& w : workers) w.join();
  Check(finished == workers.size());
  Check(bool(xe::SnapshotGate::Stop{}));
  std::puts("PASS: pending work, nested activity and 8 blocked writers");
  DispatchBarrier group(6);
  std::array<std::atomic<unsigned>, 6> counts{};
  std::atomic<bool> stop{false};
  std::array<std::thread, 6> threads;
  for (size_t i = 0; i < threads.size(); ++i) {
    threads[i] = std::thread([&, i] {
      while (!stop.load()) {
        group.Poll();
        ++counts[i];
        std::this_thread::yield();
      }
    });
  }
  auto wake = [] {};
  auto unexpected = []() -> bool { std::abort(); };
  for (int iteration = 0; iteration < 100; ++iteration) {
    Check(group.VisitStopped(2s, wake, [&] {
      unsigned before[6];
      for (size_t i = 0; i < 6; ++i) before[i] = counts[i];
      Check(!group.VisitStopped(100ms, wake, unexpected));
      std::this_thread::sleep_for(1ms);
      for (size_t i = 0; i < 6; ++i) Check(before[i] == counts[i]);
      return true;
    }));
  }
  Check(!group.VisitStopped(2s, wake, [] { return false; }));
  Check(!group.requested());
  stop = true;
  for (auto& thread : threads) thread.join();

  DispatchBarrier stalled(2);
  std::atomic<unsigned> resumed{0};
  stop = false;
  std::thread worker([&] {
    while (!stalled.requested() && !stop.load()) std::this_thread::yield();
    stalled.Poll();
    ++resumed;
  });
  Check(!stalled.VisitStopped(250ms, wake, unexpected));
  stop = true;
  worker.join();
  Check(resumed == 1);
  std::thread cancel([&] {
    while (!stalled.requested()) std::this_thread::yield();
    stalled.Shutdown();
  });
  Check(!stalled.VisitStopped(5s, wake, unexpected));
  cancel.join();
  Check(!stalled.VisitStopped(1s, wake, unexpected));
  std::puts("PASS: 6 dispatchers, 100 captures, nested request, failed visitor, timeout and shutdown");
}
