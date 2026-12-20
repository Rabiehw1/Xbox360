// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <cstdint>
#include <cstring>

namespace xe::gpu::checkpoint {

// Dimensions are independent. In particular 1x2 and 2x1 have the same
// byte count but incompatible tile pitches.
constexpr uint32_t Layout(uint32_t tiles, uint32_t sx, uint32_t sy) {
  if ((tiles != 2048 && tiles != 8192) || !sx || sx > 7 || !sy || sy > 7)
    return 0;
  return (tiles << 8) | (sx << 4) | sy;
}

constexpr uint32_t Bytes(uint32_t layout) {
  const uint32_t tiles = layout >> 8, x = (layout >> 4) & 15, y = layout & 15;
  if (!layout || layout != Layout(tiles, x, y)) return 0;
  return tiles * x * y * 80 * 16 * 4;
}

// Convert the dump shader's tile-major layout to a tightly packed image.
inline void Untile(const uint8_t* src, uint8_t* dst, uint32_t across,
                   uint32_t down, uint32_t width, uint32_t height) {
  const size_t row_bytes = size_t(width) * 4;
  for (uint32_t ty = 0; ty < down; ++ty) {
    for (uint32_t tx = 0; tx < across; ++tx) {
      for (uint32_t y = 0; y < height; ++y) {
        const size_t row = size_t(ty) * height + y;
        std::memcpy(dst + (row * across + tx) * row_bytes, src, row_bytes);
        src += row_bytes;
      }
    }
  }
}
}  // namespace xe::gpu::checkpoint
