// Released under the BSD license. See LICENSE in the root for details.
#include "xenia/base/guest_memory_image_win.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <istream>
#include <memory>
#include <ostream>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace xe::memory {
namespace {
// Virtual heaps below 0xA0000000, followed by physical memory at 4 GiB.
// All physical aliases, including XPS and the shifted 4 KiB mapping, share
// that region in the section. Never walk the managed virtual views.
constexpr uint64_t kSize = 0x120000000ull;
constexpr uint32_t kPage = 4096;
constexpr uint32_t kMaxRun = 1024 * 1024;
constexpr uint32_t kEnd = 0xffffffffu;
constexpr uint32_t kMagic = 0x314d5257;  // WRM1
using View = std::unique_ptr<void, decltype(&UnmapViewOfFile)>;
using Section = std::unique_ptr<void, decltype(&CloseHandle)>;

constexpr auto MakeCrcTable() {
  std::array<uint32_t, 256> table{};
  for (uint32_t n = 0; n < table.size(); ++n) {
    uint32_t v = n;
    for (int i = 0; i < 8; ++i) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
    table[n] = v;
  }
  return table;
}
constexpr auto kTable = MakeCrcTable();

void Update(uint32_t& crc, const void* ptr, size_t size) {
  auto data = static_cast<const uint8_t*>(ptr);
  for (size_t i = 0; i < size; ++i)
    crc = (crc >> 8) ^ kTable[(crc ^ data[i]) & 255];
}

bool InRange(uint64_t start, uint64_t end) {
  return start < end && end <= kSize &&
         (end <= 0x7f000000 || (start >= 0x80000000 && end <= 0xa0000000) ||
          start >= 0x100000000ull);
}
}  // namespace

bool WriteGuestBacking(void* mapping, std::ostream& out) {
  View view(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, kSize), UnmapViewOfFile);
  if (!view) return false;
  auto* base = static_cast<const char*>(view.get());
  uint32_t crc = ~0u;
  auto emit = [&](const void* data, size_t size) {
    Update(crc, data, size);
    return bool(out.write(static_cast<const char*>(data), size));
  };
  if (!emit(&kMagic, sizeof(kMagic))) return false;
  for (uint64_t pos = 0; pos < kSize;) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(base + pos, &info, sizeof(info)) ||
        info.BaseAddress != base + pos || !info.RegionSize) return false;
    uint64_t end = (std::min)(kSize, pos + info.RegionSize);
    if (info.State == MEM_RESERVE) {
      pos = end;
      continue;
    }
    if (info.State != MEM_COMMIT || !InRange(pos, end) ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    while (pos < end) {
      uint32_t page = uint32_t(pos / kPage);
      uint32_t length = uint32_t((std::min<uint64_t>)(end - pos, kMaxRun));
      if (!emit(&page, sizeof(page)) || !emit(&length, sizeof(length)) ||
          !emit(base + pos, length)) return false;
      pos += length;
    }
  }
  if (!emit(&kEnd, sizeof(kEnd))) return false;
  crc = ~crc;
  return bool(out.write(reinterpret_cast<const char*>(&crc), sizeof(crc)));
}

void* ReadGuestBacking(std::istream& in) {
  uint32_t crc = ~0u;
  auto read = [&](void* data, size_t size) {
    if (!in.read(static_cast<char*>(data), size)) return false;
    Update(crc, data, size);
    return true;
  };
  uint32_t magic;
  if (!read(&magic, sizeof(magic)) || magic != kMagic) return nullptr;
  // Match Memory::Initialize's allocation slack for the shifted physical view.
  SYSTEM_INFO sys{};
  GetSystemInfo(&sys);
  const auto size = kSize + sys.dwAllocationGranularity;
  Section section(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
                                     PAGE_READWRITE | SEC_RESERVE,
                                     DWORD(size >> 32), DWORD(size), nullptr),
                  CloseHandle);
  if (!section) return nullptr;
  View view(MapViewOfFile(section.get(), FILE_MAP_WRITE, 0, 0, kSize),
            UnmapViewOfFile);
  if (!view) return nullptr;
  uint64_t next = 0;
  for (;;) {
    uint32_t page, length;
    if (!read(&page, sizeof(page))) return nullptr;
    if (page == kEnd) break;
    if (!read(&length, sizeof(length)) || length > kMaxRun || length % kPage)
      return nullptr;
    uint64_t pos = uint64_t(page) * kPage;
    if (pos < next || !InRange(pos, pos + length)) return nullptr;
    auto* dest = static_cast<char*>(view.get()) + pos;
    if (!VirtualAlloc(dest, length, MEM_COMMIT, PAGE_READWRITE) ||
        !read(dest, length)) return nullptr;
    next = pos + length;
  }
  uint32_t expected;
  if (!in.read(reinterpret_cast<char*>(&expected), sizeof(expected)) ||
      expected != ~crc) return nullptr;
  return section.release();
}
// The fresh title loader has already registered physical aliases with Vulkan,
// so committing a validated image must keep their section and host addresses.
// Both section handles are owned by the caller.
bool CopyGuestBacking(void* destination, void* source) {
  if (!destination || !source || destination == source) return false;
  View input(MapViewOfFile(source, FILE_MAP_READ, 0, 0, kSize), UnmapViewOfFile);
  View output(MapViewOfFile(destination, FILE_MAP_WRITE, 0, 0, kSize),
              UnmapViewOfFile);
  if (!input || !output) return false;
  auto* src = static_cast<const char*>(input.get());
  auto* dst = static_cast<char*>(output.get());
  // Precommit before copying any bytes, and reject a fresh machine with an
  // allocation absent from the image. Never leave stale data in a hole.
  for (int pass = 0; pass < 2; ++pass) {
    for (uint64_t pos = 0; pos < kSize;) {
      MEMORY_BASIC_INFORMATION from{}, to{};
      if (!VirtualQuery(src + pos, &from, sizeof(from)) ||
          !VirtualQuery(dst + pos, &to, sizeof(to))) return false;
      size_t count = (std::min)({size_t(kSize - pos), from.RegionSize, to.RegionSize});
      if (!count) return false;
      if (from.State == MEM_COMMIT) {
        if (!InRange(pos, pos + count) ||
            (from.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        if (!pass) {
          if (to.State != MEM_COMMIT &&
              !VirtualAlloc(dst + pos, count, MEM_COMMIT, PAGE_READWRITE)) return false;
        } else {
          std::memcpy(dst + pos, src + pos, count);
        }
      } else if (from.State != MEM_RESERVE || to.State != MEM_RESERVE) {
        return false;
      }
      pos += count;
    }
  }
  return true;
}
}  // namespace xe::memory
