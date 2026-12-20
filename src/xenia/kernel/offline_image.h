// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <cstdint>
#include <vector>

namespace xe::kernel {
class XObject;
class KernelState;

// Keep the native socket implementation (and its include order) local.
struct OfflineImage {
  using Words = std::vector<uint32_t>;
  static bool CaptureSocket(XObject& object, Words& p);
  static XObject* MakeSocket(KernelState& state);
  static bool RestoreSocket(XObject& object, const Words& p);
  static bool CaptureSession(XObject& object, Words& p);
  static XObject* MakeSession(KernelState& state);
  static bool RestoreSession(XObject& object, const Words& p);
};
}  // namespace xe::kernel
