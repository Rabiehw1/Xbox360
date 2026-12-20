// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace xe::apu {
// No AVCodec pointers, handles or locks. Guest input and output rings are
// already part of RAM. A partial frame may span several decoder kicks.
struct XmaFrameImage {
  uint32_t index = 0, enabled = 0;
  std::array<uint32_t, 12> fields{};
  std::array<uint8_t, 2048> pcm{};
  std::array<uint8_t, 4096> split{};

  template <typename T>
  void SaveLegacy(const T& ctx) {
    fields = {ctx.packets_skip_, ctx.is_stream_done_, ctx.split_frame_len_,
              ctx.split_frame_len_partial_, ctx.split_frame_padding_start_};
    if (ctx.split_frame_len_partial_)
      std::copy_n(ctx.xma_frame_.data() + 1, split.size(), split.data());
  }

  template <typename T>
  bool RestoreLegacy(T& ctx) const {
    if (fields[2] > 32768 || fields[3] > 32768 || fields[4] > 7 ||
        fields[3] + fields[4] > split.size() * 8) return false;
    ctx.packets_skip_ = fields[0];
    ctx.is_stream_done_ = fields[1] != 0;
    ctx.split_frame_len_ = fields[2];
    ctx.split_frame_len_partial_ = fields[3];
    ctx.split_frame_padding_start_ = uint8_t(fields[4]);
    std::copy(split.begin(), split.end(), ctx.xma_frame_.data() + 1);
    return true;
  }
};
static_assert(sizeof(XmaFrameImage) == 14 * 4 + 2048 + 4096);

struct XmaImage {
  uint32_t decoder = 0;
  std::array<uint32_t, 16384> registers{};
  std::vector<XmaFrameImage> frames;
};
}  // namespace xe::apu
