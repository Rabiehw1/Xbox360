// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include "xenia/cpu/ppc/register_image.h"

namespace xe::kernel {

struct ThreadRegisterSnapshot {
  uint32_t thread_id;
  cpu::ppc::RegisterImage::Bytes registers;
};

}  // namespace xe::kernel
