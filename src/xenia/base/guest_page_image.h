// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include <cstdint>
#include <istream>
#include <ostream>
#include <vector>

#include "xenia/base/guest_page.h"

namespace xe::memory {

// Do not write native bit-fields: the MSVC and GCC packing rules differ.
inline uint64_t EncodePage(const PageEntry& p) {
  return uint64_t(p.base_address) | (uint64_t(p.region_page_count) << 20) |
         (uint64_t(p.allocation_protect) << 40) |
         (uint64_t(p.current_protect) << 44) | (uint64_t(p.state) << 48) |
         (uint64_t(p.initialized) << 50);
}

inline bool WriteHeap(std::ostream& out, uint32_t base, uint32_t size,
                      const std::vector<PageEntry>& pages) {
  const uint32_t header[] = {base, size, uint32_t(pages.size())};
  if (!out.write(reinterpret_cast<const char*>(header), sizeof(header)))
    return false;
  for (const auto& p : pages) {
    const uint64_t value = EncodePage(p);
    if (!out.write(reinterpret_cast<const char*>(&value), sizeof(value)))
      return false;
  }
  return true;
}

// The destination derives its layout from Memory, never from the file.
inline bool ReadHeap(std::istream& in, uint32_t base, uint32_t size,
                     std::vector<PageEntry>& pages, uint32_t& free_count) {
  uint32_t header[3];
  if (!in.read(reinterpret_cast<char*>(header), sizeof(header)) ||
      header[0] != base || header[1] != size || header[2] != pages.size())
    return false;
  std::vector<PageEntry> staged(pages.size());
  uint32_t available = 0;
  for (size_t i = 0; i < pages.size(); ++i) {
    uint64_t v;
    if (!in.read(reinterpret_cast<char*>(&v), sizeof(v)) || (v >> 51))
      return false;
    auto& p = staged[i];
    p.base_address = uint32_t(v & 0xfffff);
    p.region_page_count = uint32_t((v >> 20) & 0xfffff);
    p.allocation_protect = uint32_t((v >> 40) & 15);
    p.current_protect = uint32_t((v >> 44) & 15);
    p.state = uint32_t((v >> 48) & 3);
    p.initialized = uint32_t((v >> 50) & 1);
    if (!p.state) {
      if (v & ((1ull << 50) - 1)) return false;
      ++available;
    } else if (!(p.state & 1) || p.base_address > i ||
               p.region_page_count > pages.size() - p.base_address ||
               i - p.base_address >= p.region_page_count) {
      return false;
    }
  }
  pages.swap(staged);
  free_count = available;
  return true;
}

}  // namespace xe::memory
