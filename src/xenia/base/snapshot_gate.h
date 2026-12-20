// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace xe {

// Guest dispatchers rendezvous separately. This gate covers non-fiber work
// that may change the guest between dispatches. Never wait for a worker to
// finish with guest CPUs stopped: it may be waiting on them. Try again later.
class SnapshotGate {
 public:
  class Activity {
   public:
    Activity() {
      auto seen = count_.load();
      for (;;) {
        if (seen == kStopped) {
          std::unique_lock lock(mutex_);
          resume_.wait(lock, [] { return count_.load() != kStopped; });
          seen = count_.load();
        } else if (count_.compare_exchange_weak(seen, seen + 1)) {
          return;
        }
      }
    }
    Activity(const Activity&) = delete;
    Activity& operator=(const Activity&) = delete;
    ~Activity() { --count_; }
  };

  class Stop {
   public:
    Stop() {
      int idle = 0;
      owned_ = count_.compare_exchange_strong(idle, kStopped);
    }
    Stop(const Stop&) = delete;
    Stop& operator=(const Stop&) = delete;
    explicit operator bool() const { return owned_; }
    ~Stop() {
      if (!owned_) return;
      {
        std::lock_guard lock(mutex_);
        count_.store(0);
      }
      resume_.notify_all();
    }
   private:
    bool owned_;
  };

 private:
  static constexpr int kStopped = -1;
  inline static std::atomic<int> count_{0};
  inline static std::mutex mutex_;
  inline static std::condition_variable resume_;
};

}  // namespace xe
