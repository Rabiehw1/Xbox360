// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace xe::state {

// A local checkpoint belongs to a particular build of a title and profile.
// format must be bumped whenever the meaning of any section changes.
struct Identity {
  uint64_t title, executable, profile, version;
  bool operator==(const Identity&) const = default;
};

namespace detail {
constexpr uint64_t kMagic = 0x31545345534f4e57ull;
constexpr uint64_t kLimit = 6ull << 30;
constexpr uint64_t kHeaderBytes = 7 * sizeof(uint64_t);
using Header = std::array<uint64_t, 7>;

inline Header MakeHeader(const Identity& id) {
  return {kMagic, id.title, id.executable, id.profile, id.version, 0, 0};
}

// Detect accidental corruption, including heap metadata and device sections.
// This is not authentication. All input still requires semantic validation.
inline bool Checksum(std::istream& file, uint64_t length, uint64_t& sum) {
  if (!length || length > kLimit || !file.seekg(kHeaderBytes)) return false;
  std::vector<uint64_t> block(32768);
  uint64_t value = 0xcbf29ce484222325ull ^ length;
  while (length) {
    const size_t count = size_t((std::min)(length, uint64_t(block.size() * 8)));
    block[(count - 1) / 8] = 0;
    if (!file.read(reinterpret_cast<char*>(block.data()), count)) return false;
    for (size_t i = 0; i < (count + 7) / 8; ++i)
      value = (value ^ block[i]) * 0x100000001b3ull;
    length -= count;
  }
  sum = value;
  return true;
}
}  // namespace detail

inline bool Open(const std::filesystem::path& path, const Identity& expected,
                 std::ifstream& stream) {
  if (!expected.title || !expected.executable) return false;
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return false;
  const auto bytes = file.tellg();
  auto wanted = detail::MakeHeader(expected);
  detail::Header header{};
  if (!file.seekg(0) ||
      !file.read(reinterpret_cast<char*>(header.data()), sizeof(header)) ||
      header[5] > detail::kLimit ||
      bytes != std::streamoff(detail::kHeaderBytes + header[5])) return false;
  wanted[5] = header[5];
  if (header[0] != wanted[0] || header[1] != wanted[1] ||
      header[2] != wanted[2] || header[3] != wanted[3] ||
      header[4] != wanted[4] ||
      !detail::Checksum(file, header[5], wanted[6]) || header != wanted ||
      !file.seekg(detail::kHeaderBytes)) return false;
  stream = std::move(file);
  return true;
}

template <typename Write>
bool Replace(const std::filesystem::path& path, const Identity& id, Write write) {
  if (!id.title || !id.executable || path.filename().empty()) return false;
  namespace fs = std::filesystem;
  std::error_code ec;
  if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
  if (ec) return false;
  auto dir = path;
  dir += ".pending-" + std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
  if (!fs::create_directory(dir, ec)) return false;
  struct Temporary {
    fs::path dir, data;
    ~Temporary() {
      std::error_code ignored;
      fs::remove(data, ignored);
      fs::remove(dir, ignored);
    }
  } tmp{dir, dir / "state"};
  std::fstream file(tmp.data, std::ios::in | std::ios::out |
                              std::ios::binary | std::ios::trunc);
  auto h = detail::MakeHeader(id);
  if (!file.write(reinterpret_cast<const char*>(h.data()), sizeof(h)) ||
      !write(file) || !file.flush()) return false;
  const auto end = file.tellp();
  if (end <= std::streamoff(sizeof(h))) return false;
  h[5] = uint64_t(end) - sizeof(h);
  if (!detail::Checksum(file, h[5], h[6]) || !file.seekp(0) ||
      !file.write(reinterpret_cast<const char*>(h.data()), sizeof(h))) return false;
  file.close();
  if (!file) return false;
  // The temporary file is on the slot's own volume. Never unlink a good
  // slot first, including when Windows refuses to replace an open file.
  fs::rename(tmp.data, path, ec);
  return !ec;
}
}  // namespace xe::state
