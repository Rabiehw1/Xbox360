// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include <istream>
#include <ostream>
#include <unordered_set>
#include <vector>

#include "xenia/kernel/thread_register_snapshot.h"

namespace xe::kernel {

// Thread records never contain Windows handles, fiber pointers or absolute
// deadlines. The wait target is resolved against the restored guest table.
inline bool WriteThreadRecords(std::ostream& out,
                               const std::vector<ThreadRegisterSnapshot>& records) {
  if (records.empty() || records.size() > 65536) return false;
  uint32_t header[] = {0x31524854u, uint32_t(records.size())};
  if (!out.write(reinterpret_cast<const char*>(header), sizeof(header))) return false;
  std::unordered_set<uint32_t> ids;
  for (const auto& record : records) {
    if (!ids.insert(record.thread_id).second) return false;
    uint32_t meta[8] = {record.thread_id};
    if (record.wait) {
      const auto& w = *record.wait;
      if (w.delay && (w.handle || w.object_address || w.reason || w.pulsed ||
                      !w.timed || w.remaining_ms > UINT32_MAX)) return false;
      meta[1] = (w.delay ? 16u : 1u) | (uint32_t(w.timed) << 1) |
                (uint32_t(w.alertable) << 2) | (uint32_t(w.pulsed) << 3);
      if (!w.targets.empty()) {
        if (w.targets.size() > 64 || w.delay || w.handle || w.object_address ||
            w.pulsed) return false;
        meta[1] |= w.all ? 64u : 32u;
      }
      meta[2] = w.handle;
      meta[3] = w.object_address;
      meta[4] = w.reason;
      meta[5] = w.mode;
      meta[6] = uint32_t(w.remaining_ms);
      meta[7] = uint32_t(w.remaining_ms >> 32);
    }
    if (!out.write(reinterpret_cast<const char*>(meta), sizeof(meta)) ||
        !out.write(reinterpret_cast<const char*>(record.registers.data()),
                   record.registers.size())) return false;
    if (record.wait && !record.wait->targets.empty()) {
      uint32_t count = uint32_t(record.wait->targets.size());
      if (!out.write(reinterpret_cast<const char*>(&count), sizeof(count)))
        return false;
      for (const auto& t : record.wait->targets) {
        if (!t.handle || t.pulsed > 1 ||
            !out.write(reinterpret_cast<const char*>(&t), sizeof(t))) return false;
      }
    }
  }
  return true;
}

inline bool ReadThreadRecords(std::istream& in,
                              std::vector<ThreadRegisterSnapshot>& out) {
  uint32_t header[2];
  if (!in.read(reinterpret_cast<char*>(header), sizeof(header)) ||
      header[0] != 0x31524854u || !header[1] || header[1] > 65536)
    return false;
  std::vector<ThreadRegisterSnapshot> pending;
  std::unordered_set<uint32_t> ids;
  for (uint32_t i = 0; i < header[1]; ++i) {
    uint32_t meta[8];
    ThreadRegisterSnapshot record{};
    if (!in.read(reinterpret_cast<char*>(meta), sizeof(meta)) ||
        !in.read(reinterpret_cast<char*>(record.registers.data()),
                 record.registers.size()) ||
        !ids.insert(meta[0]).second || meta[1] > 95) return false;
    record.thread_id = meta[0];
    cpu::ppc::PPCContext check{};
    check.thread_id = meta[0];
    uint32_t pc = 0;
    if (!cpu::ppc::RegisterImage::Restore(record.registers, check, pc) ||
        pc == 0xBCBCBCBC) return false;
    if (meta[1] & 17) {
      const bool delay = (meta[1] & 16) != 0;
      if (delay && ((meta[1] & 11) != 2 || meta[2] || meta[3] ||
                    meta[4] || meta[7])) return false;
      const uint64_t ms = (uint64_t(meta[7]) << 32) | meta[6];
      if (!(meta[1] & 2) && ms) return false;
      record.wait = SingleWaitSnapshot{meta[2], meta[3], meta[4], meta[5], ms,
                                       bool(meta[1] & 2), bool(meta[1] & 4),
                                       bool(meta[1] & 8), delay};
      if (meta[1] & 96) {
        uint32_t count;
        if (delay || (meta[1] & 8) || meta[2] || meta[3] ||
            !in.read(reinterpret_cast<char*>(&count), sizeof(count)) ||
            !count || count > 64) return false;
        record.wait->all = (meta[1] & 64) != 0;
        record.wait->targets.resize(count);
        std::unordered_set<uint32_t> seen;
        for (auto& t : record.wait->targets) {
          if (!in.read(reinterpret_cast<char*>(&t), sizeof(t)) ||
              !t.handle || t.pulsed > 1 ||
              (record.wait->all && (t.pulsed || !seen.insert(t.handle).second)))
            return false;
        }
      }
    } else {
      for (size_t j = 1; j < 8; ++j) if (meta[j]) return false;
    }
    pending.push_back(record);
  }
  out.swap(pending);
  return true;
}
}  // namespace xe::kernel
