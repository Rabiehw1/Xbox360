/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2013 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_KERNEL_XTIMER_H_
#define XENIA_KERNEL_XTIMER_H_

#include <atomic>
#include <mutex>

#include "xenia/base/threading.h"
#include "xenia/kernel/xobject.h"
#include "xenia/xbox.h"

namespace xe {
namespace kernel {

class XThread;

class XTimer : public XObject {
  friend class KernelImageCapture;
  friend class KernelImageRestore;

 public:
  static const XObject::Type kObjectType = XObject::Type::Timer;

  explicit XTimer(KernelState* kernel_state, bool host_object = false);
  ~XTimer() override;

  void Initialize(uint32_t timer_type);
  // Backs a KTIMER the guest initialized itself.
  void InitializeNative(void* native_ptr, const X_DISPATCH_HEADER* header);

  // |dpc| is the KDPC KeSetTimerEx passes, queued on each expiry.
  X_STATUS SetTimer(int64_t due_time, uint32_t period_ms, uint32_t routine,
                    uint32_t routine_arg, bool resume, uint32_t dpc = 0);
  X_STATUS Cancel();
  bool IsSignaled();

  // Disarms every timer so none fires into a kernel being torn down.
  static void CancelAll();

 protected:
  xe::threading::WaitHandle* GetWaitHandle() override { return signal_.get(); }

 private:
  // Callers must cancel the host timer first.
  void RemoveApc();
  X_STATUS Arm(int64_t due_time, uint32_t period_ms, uint32_t routine,
               uint32_t routine_arg, uint32_t dpc, bool restoring);

  std::unique_ptr<xe::threading::Timer> timer_;
  // Set by the expiry callback, so a waiter it wakes finds it signaled.
  std::unique_ptr<xe::threading::Event> signal_;
  std::mutex timer_lock_;

  // Reused across expiries like the KAPC a KTIMER embeds.
  // Worker and SetTimer synchronize through Cancel. The callback advances
  // only the expiry and holds a snapshot activity while it does so.
  uint32_t timer_type_ = 0;
  uint32_t period_ = 0;
  uint32_t routine_ = 0;
  uint32_t routine_arg_ = 0;
  uint32_t dpc_ = 0;
  std::atomic<uint64_t> expiry_ms_{0};
  uint32_t apc_ptr_ = 0;
  object_ref<XThread> apc_thread_;
};

}  // namespace kernel
}  // namespace xe

#endif  // XENIA_KERNEL_XTIMER_H_
