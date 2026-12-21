// Waternoose Windows startup contract. Only the UI thread owns playback.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>

namespace xe::opening {
inline std::string power_on;
inline uintptr_t cover = 0;
inline std::atomic<bool> active{false};
// UI thread only. Preserve the request, never the old presenter's resources.
inline bool awaiting_frame = false;
inline bool relaunch_pending = false;
}  // namespace xe::opening
