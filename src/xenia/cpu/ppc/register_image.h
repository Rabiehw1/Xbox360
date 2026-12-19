// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

#include "xenia/cpu/ppc/ppc_context.h"

namespace xe::cpu::ppc {

// Register section of a stopped thread. Host pointers, TLBs, profiler and
// preemption flags belong to the destination process. The continuation PC
// must be supplied by the caller, never inferred from LR or diagnostic PCs.
class RegisterImage {
 public:
  static constexpr uint32_t kVersion = 1;
  static constexpr size_t kSize =
      3 * 4 + 32 * 8 + 3 * 8 + 32 * 8 + 129 * 16 + 8 * 4 + 4 + 4 + 1 + 4;
  using Bytes = std::array<uint8_t, kSize>;

  static Bytes Capture(const PPCContext& context, uint32_t pc) {
    Bytes result{};
    size_t pos = 0;
    auto put = [&](const auto& field) {
      std::memcpy(result.data() + pos, &field, sizeof(field));
      pos += sizeof(field);
    };
    put(kVersion);
    put(context.thread_id);
    put(pc);
    Fields(context, put);
    return result;
  }

  // The loader must also check that the PC belongs to executable guest
  // memory before allowing the scheduler to dispatch this thread.
  static bool Restore(std::span<const uint8_t> bytes, PPCContext& context,
                      uint32_t& pc) {
    if (bytes.size() != kSize) return false;
    size_t pos = 0;
    auto get = [&](auto& field) {
      std::memcpy(&field, bytes.data() + pos, sizeof(field));
      pos += sizeof(field);
    };
    uint32_t version, id, address;
    get(version);
    get(id);
    get(address);
    if (version != kVersion || id != context.thread_id || !address ||
        (address & 3)) {
      return false;
    }
    PPCContext staged{};
    Fields(staged, get);
    if (pos != kSize || staged.xer_ca > 1 || staged.xer_ov > 1 ||
        staged.xer_so > 1 || staged.xer_count > 127) {
      return false;
    }
    pos = 3 * sizeof(uint32_t);
    Fields(context, get);
    pc = address;
    return true;
  }

 private:
  template <class Context, class Transfer>
  static void Fields(Context& c, Transfer transfer) {
    static_assert(std::endian::native == std::endian::little);
    static_assert(sizeof(c.v) == 128 * 16 && sizeof(c.vscr_vec) == 16);
    transfer(c.r);
    transfer(c.ctr);
    transfer(c.lr);
    transfer(c.msr);
    transfer(c.f);
    transfer(c.v);
    transfer(c.vscr_vec);
    transfer(c.cr0.value);
    transfer(c.cr1.value);
    transfer(c.cr2.value);
    transfer(c.cr3.value);
    transfer(c.cr4.value);
    transfer(c.cr5.value);
    transfer(c.cr6.value);
    transfer(c.cr7.value);
    transfer(c.fpscr.value);
    transfer(c.xer_ca);
    transfer(c.xer_ov);
    transfer(c.xer_so);
    transfer(c.xer_count);
    transfer(c.vscr_sat);
    transfer(c.vrsave);
  }
};

}  // namespace xe::cpu::ppc
