// Run in two Windows processes with "write <path>", then "read <path>".
#include "xenia/base/guest_memory_image_win.h"
#include "xenia/base/guest_page_image.h"
#include "xenia/gpu/edram_image.h"
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>

static void Check(bool ok) {
  if (!ok) {
    std::fprintf(stderr, "failure, last win32 error %lu\n", GetLastError());
    std::exit(1);
  }
}

int main(int argc, char** argv) {
  using namespace xe::memory;
  Check(argc == 3);
  using namespace xe::gpu::checkpoint;
  static_assert(Bytes(Layout(2048, 1, 1)) == 10u << 20);
  static_assert(Bytes(Layout(8192, 2, 2)) == 160u << 20);
  static_assert(Layout(2048, 2, 1) != Layout(2048, 1, 2));
  static_assert(!Layout(0, 1, 1) && !Layout(2048, 8, 1) && !Bytes(~0u));
  for (uint32_t sx : {1u, 2u, 4u}) {
    for (uint32_t sy : {1u, 2u, 3u}) {
      const uint32_t w = 80 * sx, h = 16 * sy;
      std::vector<uint32_t> tiled(w * h * 6), linear(tiled.size());
      for (uint32_t i = 0; i < tiled.size(); ++i) tiled[i] = i;
      Untile(reinterpret_cast<const uint8_t*>(tiled.data()),
             reinterpret_cast<uint8_t*>(linear.data()), 3, 2, w, h);
      for (uint32_t y = 0; y < h * 2; ++y) {
        for (uint32_t x = 0; x < w * 3; ++x) {
          uint32_t tile = (y / h) * 3 + x / w;
          Check(linear[y * w * 3 + x] == tile * w * h + (y % h) * w + x % w);
        }
      }
    }
  }
  std::puts("PASS: native, scaled and asymmetric EDRAM sample layouts");
  std::vector<xe::PageEntry> pages(5);
  pages[0].initialized = 1;
  for (size_t i = 1; i < 4; ++i) {
    auto& p = pages[i];
    p.base_address = 1;
    p.region_page_count = 3;
    p.state = i == 3 ? 1 : 3;
    p.allocation_protect = 3;
    p.current_protect = i == 2 ? 1 : 3;
  }
  std::stringstream table;
  Check(WriteHeap(table, 0x90000000, 4096, pages));
  std::vector<xe::PageEntry> decoded(5);
  uint32_t free_count = 0;
  Check(ReadHeap(table, 0x90000000, 4096, decoded, free_count));
  Check(free_count == 2);
  for (size_t i = 0; i < pages.size(); ++i)
    Check(EncodePage(decoded[i]) == EncodePage(pages[i]));
  auto invalid = table.str();
  invalid[20] = 4;
  std::istringstream corrupt(invalid);
  Check(!ReadHeap(corrupt, 0x90000000, 4096, decoded, free_count));
  Check(decoded[1].base_address == 1 && free_count == 2);
  if (std::string_view(argv[1]) == "write") {
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
        PAGE_READWRITE | SEC_RESERVE, 1, 0x20010000, nullptr);
    Check(section != nullptr);
    auto* view = static_cast<char*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0));
    Check(view != nullptr);
    for (auto pos : {0x10000ull, 0x80100000ull, 0x100001000ull, 0x11ffff000ull}) {
      Check(VirtualAlloc(view + pos, 4096, MEM_COMMIT, PAGE_READWRITE) != nullptr);
      view[pos] = char(1 + (pos >> 28));
    }
    Check(VirtualAlloc(view + 0x200000, 0x202000, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    view[0x401fff] = 'T';
    DWORD old;
    Check(VirtualProtect(view + 0x10000, 4096, PAGE_NOACCESS, &old));
    std::ofstream out(argv[2], std::ios::binary);
    Check(WriteGuestBacking(section, out));
    out.close();
    Check(out.good());
    MEMORY_BASIC_INFORMATION info{};
    Check(VirtualQuery(view + 0x10000, &info, sizeof(info)) && info.Protect == PAGE_NOACCESS);
    UnmapViewOfFile(view);
    CloseHandle(section);
    return 0;
  }
  Check(std::string_view(argv[1]) == "read");
  std::ifstream in(argv[2], std::ios::binary);
  HANDLE section = ReadGuestBacking(in);
  Check(section != nullptr && in.peek() == EOF);
  auto* first = static_cast<char*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0));
  auto* alias = static_cast<char*>(MapViewOfFile(section, FILE_MAP_WRITE, 1, 0, 65536));
  Check(first && alias);
  for (auto pos : {0x10000ull, 0x80100000ull, 0x100001000ull, 0x11ffff000ull})
    Check(first[pos] == char(1 + (pos >> 28)));
  Check(first[0x401fff] == 'T');
  alias[4096] = 'Y';
  Check(first[0x100001000ull] == 'Y');
  MEMORY_BASIC_INFORMATION info{};
  Check(VirtualQuery(first + 0x100000, &info, sizeof(info)) && info.State == MEM_RESERVE);
  HANDLE fresh = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
      PAGE_READWRITE | SEC_RESERVE, 1, 0x20010000, nullptr);
  Check(fresh != nullptr);
  auto* held = static_cast<char*>(MapViewOfFile(fresh, FILE_MAP_WRITE, 0, 0, 0));
  Check(held && xe::memory::CopyGuestBacking(fresh, section));
  Check(held[0x401fff] == 'T' && held[0x100001000ull] == 'Y');
  Check(VirtualAlloc(held + 0x100000, 4096, MEM_COMMIT, PAGE_READWRITE));
  held[0x401fff] = 'Z';
  Check(!xe::memory::CopyGuestBacking(fresh, section));
  Check(held[0x401fff] == 'Z');
  UnmapViewOfFile(held);
  CloseHandle(fresh);
  UnmapViewOfFile(alias);
  UnmapViewOfFile(first);
  CloseHandle(section);
  std::ifstream data(argv[2], std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(data)), {});
  Check(bytes.size() < 3 * 1024 * 1024);
  auto reject = [](std::string s) {
    std::istringstream bad(s);
    Check(ReadGuestBacking(bad) == nullptr);
  };
  reject(bytes.substr(0, bytes.size() - 1));
  reject(bytes.substr(0, 22));
  bytes[33] ^= 1;
  reject(bytes);
  bytes[11] = 127;
  reject(bytes);
  std::puts("PASS: sparse 4.5 GiB section, virtual/physical aliases, protections, split runs, malformed records");
}
