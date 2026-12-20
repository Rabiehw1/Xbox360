// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <istream>
#include <ostream>
#include <string>
#include <unordered_set>
#include <vector>

namespace xe::kernel {

// One record per object, not per handle. The first handle is the primary,
// even if a duplicate occupies a lower table slot.
struct ObjectImage {
  struct Alias { uint32_t value, references; };
  uint32_t type = 0, body = 0, body_type = 0, flags = 0;
  std::string name, path;
  std::vector<Alias> handles;
  std::vector<uint32_t> waiters;
  std::vector<uint32_t> payload;
  std::string search_pattern{};
};

struct KernelImage {
  uint32_t guest_capacity = 0, host_capacity = 0;
  uint32_t next_guest = 0, next_host = 0;
  std::vector<ObjectImage> objects;
};

namespace detail {
// Use the same layout and limits in both directions. No struct padding,
// host handles, native pointers or size_t fields go into the stream.
template <bool Read, typename Stream, typename Image>
bool TransferKernel(Stream& stream, Image& image) {
  static_assert(std::endian::native == std::endian::little);
  constexpr uint32_t limit = 1u << 20;
  size_t remaining = 64u << 20;
  auto word = [&](auto& n) {
    static_assert(sizeof(n) == 4);
    if (remaining < 4) return false;
    remaining -= 4;
    if constexpr (Read) stream.read(reinterpret_cast<char*>(&n), 4);
    else stream.write(reinterpret_cast<const char*>(&n), 4);
    return bool(stream);
  };
  auto length = [&](auto& v, uint32_t maximum, size_t width) {
    if (v.size() > maximum) return false;
    uint32_t n = uint32_t(v.size());
    if (!word(n) || n > maximum || n > remaining / width) return false;
    if constexpr (Read) v.resize(n);
    return true;
  };
  auto text = [&](auto& s) {
    if (!length(s, 4096, 1)) return false;
    remaining -= s.size();
    if constexpr (Read) stream.read(s.data(), s.size());
    else stream.write(s.data(), s.size());
    return bool(stream) && s.find(char(0)) == std::string::npos;
  };
  uint32_t magic = 0x314a424f;
  if (!word(magic) || magic != 0x314a424f ||
      !word(image.guest_capacity) || !word(image.host_capacity) ||
      !word(image.next_guest) || !word(image.next_host) ||
      image.guest_capacity > limit || image.host_capacity > limit ||
      image.next_guest > image.guest_capacity ||
      image.next_host > image.host_capacity ||
      !length(image.objects, 65536, 36)) return false;
  std::unordered_set<uint32_t> used;
  for (auto& obj : image.objects) {
    if (!word(obj.type) || obj.type > 14 || !word(obj.body) ||
        !word(obj.body_type) || !word(obj.flags) || obj.flags > 3 ||
        !text(obj.name) || !text(obj.path) || !text(obj.search_pattern) ||
        !length(obj.handles, 65536, 8)) return false;
    for (auto& h : obj.handles) {
      if (!word(h.value) || !word(h.references) ||
          !h.references || h.references > limit ||
          !h.value || (h.value & 3)) return false;
      bool host = h.value > 0x01000000 && h.value < 0xf8000000;
      uint32_t base = host ? 0x01000000 : (obj.type == 10 ? 0u : 0xf8000000);
      uint32_t slot = (h.value - base) >> 2;
      if (slot >= (host ? image.host_capacity : image.guest_capacity) ||
          !used.insert(slot | (host ? 0x80000000u : 0)).second) return false;
    }
    if (!length(obj.waiters, 65536, 4)) return false;
    std::unordered_set<uint32_t> seen;
    for (auto& id : obj.waiters) {
      if (!word(id) || !id || !seen.insert(id).second) return false;
    }
    if (!length(obj.payload, 65536, 4)) return false;
    for (auto& value : obj.payload) if (!word(value)) return false;
  }
  return true;
}
}  // namespace detail

inline bool WriteKernel(std::ostream& stream, const KernelImage& image) {
  return detail::TransferKernel<false>(stream, image);
}
inline bool ReadKernel(std::istream& stream, KernelImage& image) {
  KernelImage staged;
  if (!detail::TransferKernel<true>(stream, staged)) return false;
  image = std::move(staged);
  return true;
}
}  // namespace xe::kernel
