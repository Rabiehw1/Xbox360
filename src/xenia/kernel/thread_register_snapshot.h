// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <optional>
#include <vector>

#include "xenia/cpu/ppc/register_image.h"

namespace xe::kernel {

struct SingleWaitSnapshot {
  uint32_t handle;
  uint32_t object_address;
  uint32_t reason;
  uint32_t mode;
  uint64_t remaining_ms;
  bool timed;
  bool alertable;
  bool pulsed;
  // A delay has no dispatcher object. remaining_ms is already host-scaled.
  bool delay = false;
  struct Target {
    uint32_t handle, address, pulsed;
  };
  bool all = false;
  std::vector<Target> targets{};
};

struct ThreadRegisterSnapshot {
  uint32_t thread_id;
  cpu::ppc::RegisterImage::Bytes registers;
  // A pending direct wait must complete and supply r3 before dispatching
  // the saved return PC. Timeouts are relative to the instant of capture.
  std::optional<SingleWaitSnapshot> wait;
};

}  // namespace xe::kernel
