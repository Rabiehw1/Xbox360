// Run "write <file>" and "read <file>" in separate processes.
#include "xenia/cpu/ppc/register_image.h"
#include "xenia/kernel/thread_snapshot_io.h"
#include "xenia/kernel/kernel_image.h"
#include <sstream>
#include "xenia/base/state_file.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>

using xe::cpu::ppc::PPCContext;
using xe::cpu::ppc::RegisterImage;

static void Check(bool ok) {
  if (!ok) std::abort();
}

int main(int argc, char** argv) {
  Check(argc == 3);
  const xe::state::Identity identity{1, 2, 3, 4};
  PPCContext ctx{};
  for (int restore = 0; restore < 2; ++restore) {
    xe::cpu::ppc::GuestEntryScope wait(&ctx);
    Check(ctx.guest_entry_depth == 1);
    {
      xe::cpu::ppc::GuestEntryScope callback(&ctx);
      Check(ctx.guest_entry_depth == 2);
    }
    Check(ctx.guest_entry_depth == 1);
  }
  Check(ctx.guest_entry_depth == 0);
  std::puts("PASS: restored wait entry depth and nested callback exclusion");
  uint8_t memory[8]{};
  ctx.thread_id = 47;
  ctx.virtual_membase = memory;
  constexpr uint32_t kAddress = 0x82010400;
  if (std::string_view(argv[1]) == "write") {
    ctx.r[31] = 0x123456789abcdef0ull;
    ctx.lr = 0x82051148;
    ctx.ctr = 0x90000020;
    ctx.msr = 0x12340000;
    ctx.f[19] = std::bit_cast<double>(0x7ff8000000000567ull);
    std::memset(&ctx.v[127], 0xa7, 16);
    ctx.cr5.value = 0x01000100;
    ctx.fpscr.value = 0x80000004;
    ctx.xer_ca = 1;
    ctx.xer_count = 76;
    ctx.vrsave = 0xdeadbeef;
    ctx.scratch = 42;
    ctx.preempt_requested = 1;
    auto bytes = RegisterImage::Capture(ctx, kAddress);
    Check(xe::state::Replace(argv[2], identity,
        [](std::ostream& old) { old << "old"; return true; }));
    Check(xe::state::Replace(argv[2], identity, [&](std::ostream& out) {
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    xe::kernel::ThreadRegisterSnapshot record{ctx.thread_id, bytes, {}};
    record.wait = xe::kernel::SingleWaitSnapshot{
        20, 0x30102000, 3, 1, 0x100000005ull, true, false, true};
      return xe::kernel::WriteThreadRecords(out, {record});
    }));
    Check(!xe::state::Replace(argv[2], identity,
        [](std::ostream& bad) { bad << "partial"; return false; }));
    return 0;
  }
  Check(std::string_view(argv[1]) == "read");
  RegisterImage::Bytes bytes{};
  std::ifstream in;
  Check(!xe::state::Open(argv[2], {9, 2, 3, 4}, in));
  Check(!xe::state::Open(argv[2], {1, 2, 4, 4}, in));
  Check(!xe::state::Open(argv[2], {1, 4, 3, 4}, in));
  Check(xe::state::Open(argv[2], identity, in));
  in.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
  std::vector<xe::kernel::ThreadRegisterSnapshot> restored;
  Check(xe::kernel::ReadThreadRecords(in, restored));
  Check(in.good() && in.peek() == EOF);
  in.close();
  {
    std::fstream damaged(argv[2], std::ios::binary | std::ios::in | std::ios::out);
    damaged.seekp(80);
    damaged.put(char(0x55));
  }
  Check(!xe::state::Open(argv[2], identity, in));
  std::puts("PASS: slot replacement, failed save rollback, identity and corruption checks");
  Check(restored.size() == 1 && restored[0].thread_id == 47);
  Check(restored[0].wait && restored[0].wait->remaining_ms == 0x100000005ull);
  Check(restored[0].wait->pulsed && !restored[0].wait->alertable &&
        restored[0].wait->handle == 20 && restored[0].registers == bytes);
  std::ostringstream invalid;
  Check(!xe::kernel::WriteThreadRecords(invalid, {restored[0], restored[0]}));
  std::istringstream short_input(invalid.str());
  Check(!xe::kernel::ReadThreadRecords(short_input, restored));
  Check(restored.size() == 1 && restored[0].thread_id == 47);
  for (bool all : {false, true}) {
    auto multi = restored.front();
    multi.wait = xe::kernel::SingleWaitSnapshot{0, 0, 6, 1, 640, true,
                                                 true, false};
    multi.wait->all = all;
    for (uint32_t i = 1; i <= 64; ++i) {
      multi.wait->targets.push_back({4 * i, 0x30000000 + 128 * i,
                                     uint32_t(!all && i == 3)});
    }
    std::stringstream stream;
    Check(xe::kernel::WriteThreadRecords(stream, {multi}));
    decltype(restored) loaded;
    Check(xe::kernel::ReadThreadRecords(stream, loaded));
    const auto& w = *loaded.front().wait;
    Check(w.all == all && w.targets.size() == 64 && w.timed &&
          w.remaining_ms == 640 && w.alertable);
    for (uint32_t i = 0; i < 64; ++i) {
      Check(w.targets[i].handle == 4 * (i + 1) &&
            w.targets[i].address == 0x30000000 + 128 * (i + 1) &&
            w.targets[i].pulsed == uint32_t(!all && i == 2));
    }
    auto truncated = stream.str();
    truncated.pop_back();
    std::istringstream cut(truncated);
    Check(!xe::kernel::ReadThreadRecords(cut, loaded));
    multi.wait->targets.push_back({400, 0x31000000, 0});
    Check(!xe::kernel::WriteThreadRecords(stream, {multi}));
  }
  std::puts("PASS: WaitAny and WaitAll order, pulses, timeouts and bounds");
  auto delayed = restored.front();
  delayed.wait = xe::kernel::SingleWaitSnapshot{0, 0, 0, 1, 325, true, true,
                                                false, true};
  std::stringstream delay_stream;
  Check(xe::kernel::WriteThreadRecords(delay_stream, {delayed}));
  Check(xe::kernel::ReadThreadRecords(delay_stream, restored));
  Check(restored.front().wait && restored.front().wait->delay &&
        restored.front().wait->remaining_ms == 325 && restored.front().wait->alertable);
  delayed.wait->handle = 4;
  Check(!xe::kernel::WriteThreadRecords(delay_stream, {delayed}));
  auto conflict = delay_stream.str();
  conflict[12] |= 1;
  std::istringstream malformed(conflict);
  Check(!xe::kernel::ReadThreadRecords(malformed, restored));
  uint32_t pc = 0;
  for (size_t i = 0; i < bytes.size(); ++i) {
    Check(!RegisterImage::Restore(std::span(bytes).first(i), ctx, pc));
  }
  for (size_t at : {size_t(0), size_t(4), size_t(8), bytes.size() - 9}) {
    auto bad = bytes;
    bad[at] ^= at == 8 ? 1 : 8;
    Check(!RegisterImage::Restore(bad, ctx, pc));
    Check(ctx.r[31] == 0 && pc == 0);
  }
  ctx.guest_entry_depth = 2;
  Check(RegisterImage::Restore(bytes, ctx, pc));
  Check(ctx.guest_entry_depth == 2);
  Check(pc == kAddress && ctx.r[31] == 0x123456789abcdef0ull);
  Check(ctx.lr == 0x82051148 && ctx.ctr == 0x90000020 && ctx.msr == 0x12340000);
  Check(std::bit_cast<uint64_t>(ctx.f[19]) == 0x7ff8000000000567ull);
  Check(ctx.cr5.value == 0x01000100 && ctx.fpscr.value == 0x80000004);
  Check(ctx.xer_ca == 1 && ctx.xer_count == 76 && ctx.vrsave == 0xdeadbeef);
  Check(reinterpret_cast<uint8_t*>(&ctx.v[127])[15] == 0xa7);
  Check(ctx.virtual_membase == memory && !ctx.scratch && !ctx.preempt_requested);
  Check(bytes == RegisterImage::Capture(ctx, pc));
  xe::kernel::KernelImage table;
  table.guest_capacity = table.host_capacity = 16384;
  table.next_guest = 41;
  table.objects.push_back({2, 0x12340000, 0, 2, "Signal", "",
                           {{0xf80000a0, 2}, {0x01000004, 1}}, {47, 53}, {0, 1}});
  table.objects.push_back({3, 0x12350000, 0, 2, "", "game:/file",
                           {{0xf8000000, 1}}, {}, {0xabcdef01, 3, 1, 1, 0, 1, 0}});
  std::stringstream kernel;
  Check(xe::kernel::WriteKernel(kernel, table));
  xe::kernel::KernelImage output;
  Check(xe::kernel::ReadKernel(kernel, output));
  Check(output.objects.size() == 2 && output.objects[0].waiters[1] == 53 &&
        output.objects[0].handles[0].references == 2 &&
        output.objects[1].payload[0] == 0xabcdef01);
  for (size_t n = 0; n < kernel.str().size(); ++n) {
    std::istringstream cut(kernel.str().substr(0, n));
    Check(!xe::kernel::ReadKernel(cut, output));
    Check(output.objects.size() == 2);
  }
  table.objects[1].handles[0].value = 0xf80000a0;
  std::ostringstream duplicate;
  Check(!xe::kernel::WriteKernel(duplicate, table));
  std::puts("PASS: object identity, handle aliases, queue order and truncation");
  std::puts("PASS: cross-process PowerPC registers, host isolation, invalid records");
}
