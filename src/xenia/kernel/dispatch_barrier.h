// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>

namespace xe::kernel {

// Stops dispatchers on their idle stacks. A guest suspend request alone
// doesn't guarantee that a running fiber has actually left guest code.
class DispatchBarrier {
 public:
  explicit DispatchBarrier(size_t count) : count_(count) {}

  bool requested() const { return requested_.load(); }

  void Poll() {
    if (!requested()) return;
    std::unique_lock guard(lock_);
    if (!requested()) return;
    if (++waiting_ == count_) arrived_.notify_one();
    resume_.wait(guard, [this] { return !requested(); });
    --waiting_;
  }

  template <class Wake, class Visit>
  bool VisitStopped(std::chrono::milliseconds timeout, Wake wake, Visit visit) {
    // Don't queue another capture behind a potentially slow disk operation.
    if (requested()) return false;
    std::unique_lock owner(owner_, std::try_to_lock);
    if (!owner || !count_ || timeout.count() <= 0) return false;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    {
      std::lock_guard guard(lock_);
      if (stopping_) return false;
      requested_.store(true);
    }
    struct Release {
      DispatchBarrier& barrier;
      ~Release() { barrier.Resume(); }
    } release{*this};
    wake();
    {
      std::unique_lock guard(lock_);
      if (!arrived_.wait_until(guard, deadline, [this] {
            return stopping_ || waiting_ == count_;
          }) || stopping_ || std::chrono::steady_clock::now() >= deadline) {
        return false;
      }
    }
    return visit();
  }

  // Cancel a pending capture. If a visitor already owns the paused machine,
  // let it leave before destroying any of the resources it is inspecting.
  void Shutdown() {
    {
      std::lock_guard guard(lock_);
      stopping_ = true;
      arrived_.notify_one();
    }
    std::lock_guard drain(owner_);
  }

 private:
  void Resume() {
    std::lock_guard guard(lock_);
    requested_.store(false);
    resume_.notify_all();
  }

  const size_t count_;
  std::mutex owner_, lock_;
  std::condition_variable arrived_, resume_;
  std::atomic<bool> requested_{false};
  size_t waiting_ = 0;
  bool stopping_ = false;
};

}  // namespace xe::kernel
