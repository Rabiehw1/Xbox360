// Run "write <file>" and "read <file>" in separate processes.
#include "xenia/cpu/ppc/register_image.h"
#include "xenia/kernel/thread_snapshot_io.h"
#include <sstream>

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
  PPCContext ctx{};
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
    std::ofstream out(argv[2], std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    xe::kernel::ThreadRegisterSnapshot record{ctx.thread_id, bytes, {}};
    record.wait = xe::kernel::SingleWaitSnapshot{
        20, 0x30102000, 3, 1, 0x100000005ull, true, false, true};
    Check(xe::kernel::WriteThreadRecords(out, {record}));
    out.close();
    Check(out.good());
    return 0;
  }
  Check(std::string_view(argv[1]) == "read");
  RegisterImage::Bytes bytes{};
  std::ifstream in(argv[2], std::ios::binary);
  in.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
  std::vector<xe::kernel::ThreadRegisterSnapshot> restored;
  Check(xe::kernel::ReadThreadRecords(in, restored));
  Check(in.good() && in.peek() == EOF);
  Check(restored.size() == 1 && restored[0].thread_id == 47);
  Check(restored[0].wait && restored[0].wait->remaining_ms == 0x100000005ull);
  Check(restored[0].wait->pulsed && !restored[0].wait->alertable &&
        restored[0].wait->handle == 20 && restored[0].registers == bytes);
  std::ostringstream invalid;
  Check(!xe::kernel::WriteThreadRecords(invalid, {restored[0], restored[0]}));
  std::istringstream short_input(invalid.str());
  Check(!xe::kernel::ReadThreadRecords(short_input, restored));
  Check(restored.size() == 1 && restored[0].thread_id == 47);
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
  std::puts("PASS: cross-process PowerPC registers, host isolation, invalid records");
}
