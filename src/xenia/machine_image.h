// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include <filesystem>
#include <memory>
#include <type_traits>
#include <thread>

#include "xenia/apu/audio_system.h"
#include "xenia/base/clock.h"
#include "xenia/base/state_file.h"
#include "xenia/emulator.h"
#include "xenia/gpu/edram_image.h"
#include "xenia/gpu/command_processor.h"
#include "xenia/gpu/graphics_system.h"
#include "xenia/kernel/guest_scheduler.h"
#include "xenia/kernel/kernel_image.h"
#include "xenia/kernel/kernel_image_restore.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/thread_snapshot_io.h"
#include "xenia/kernel/user_module.h"
#include "xenia/kernel/xam/profile_manager.h"
#include "xenia/kernel/xam/xam_state.h"
#include "xenia/memory.h"

namespace xe::state {
struct MachineImage {
  uint64_t ticks = 0, system_time = 0;
  std::vector<kernel::ThreadRegisterSnapshot> threads;
  kernel::KernelImage objects;
  apu::AudioSystem::AudioImage audio{};
  gpu::CommandProcessor::GraphicsImage graphics{};

  template <bool Read, class Stream>
  bool Devices(Stream& stream, uint32_t layout = 0) {
    auto transfer = [&](auto& value) {
      static_assert(std::is_trivially_copyable_v<std::remove_reference_t<decltype(value)>>);
      if constexpr (Read)
        stream.read(reinterpret_cast<char*>(&value), sizeof(value));
      else
        stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
      return bool(stream);
    };
    auto array = [&](auto& items, uint32_t limit, bool exact = false) {
      if (items.size() > limit) return false;
      uint32_t length = uint32_t(items.size());
      if (!transfer(length) || length > limit || (exact && length != limit))
        return false;
      if constexpr (Read) items.resize(length);
      if (!length) return true;
      size_t bytes = length * sizeof(items[0]);
      if constexpr (Read)
        stream.read(reinterpret_cast<char*>(items.data()), bytes);
      else
        stream.write(reinterpret_cast<const char*>(items.data()), bytes);
      return bool(stream);
    };
    if (!transfer(ticks) || !transfer(system_time) ||
        !transfer(audio.xma.decoder) || !transfer(audio.xma.registers) ||
        !array(audio.xma.frames, 320)) return false;
    for (auto& s : audio.slots) {
      if (!transfer(s.occupied) || s.occupied > 1 || !transfer(s.callback) ||
          !transfer(s.argument) || !transfer(s.wrapped) || !transfer(s.changed) ||
          !transfer(s.remaining_us)) return false;
    }
    auto& g = graphics;
    return transfer(audio.volumes) && transfer(g.registers) && transfer(g.gamma) &&
           transfer(g.pwl) && transfer(g.component) && transfer(g.counter) &&
           transfer(g.base) && transfer(g.size) && transfer(g.read) &&
           transfer(g.write) && transfer(g.frequency) && transfer(g.writeback) &&
           transfer(g.select) && transfer(g.mask) && transfer(g.vertex_address) &&
           transfer(g.interrupt) && transfer(g.interrupt_data) &&
           array(g.vertex, 65536) && array(g.pixel, 65536) &&
           array(g.microengine, 65536) && array(g.edram, gpu::checkpoint::Bytes(layout), true) &&
           !g.edram.empty();
  }

  bool Read(std::istream& stream, uint32_t layout) {
    return kernel::ReadThreadRecords(stream, threads) &&
           kernel::ReadKernel(stream, objects) && Devices<true>(stream, layout);
  }
};

inline Identity CurrentIdentity(Emulator& machine) {
  auto* kernel = machine.kernel_state();
  auto module = kernel->GetExecutableModule();
  auto* profile = kernel->xam_state()->profile_manager()->GetProfile(uint8_t(0));
  auto* gpu = machine.graphics_system();
  auto* cp = gpu ? gpu->command_processor() : nullptr;
  const auto layout = cp ? cp->CheckpointLayout() : 0u;
  return {machine.title_id(), module ? module->hash().value_or(0) : 0,
          profile ? profile->xuid() : 0, (uint64_t(layout) << 32) | 4u};
}

// Called on the command processor worker at a primary buffer boundary.
// Resume the machine before checksumming the file or committing the slot.
class CaptureBuffer : public std::streambuf {
 public:
  bool Write(std::ostream& out) const {
    for (size_t i = 0; i < blocks_.size(); ++i) {
      const auto count = i + 1 == blocks_.size() ? pptr() - pbase() : kBlock;
      if (!out.write(blocks_[i].get(), count)) return false;
    }
    return !blocks_.empty();
  }

 protected:
  int_type overflow(int_type ch) override {
    if (traits_type::eq_int_type(ch, traits_type::eof()))
      return traits_type::not_eof(ch);
    blocks_.emplace_back(std::make_unique_for_overwrite<char[]>(kBlock));
    auto* data = blocks_.back().get();
    setp(data, data + kBlock);
    *pptr() = traits_type::to_char_type(ch);
    pbump(1);
    return ch;
  }

 private:
  static constexpr std::ptrdiff_t kBlock = 1024 * 1024;
  std::vector<std::unique_ptr<char[]>> blocks_;
};

inline bool CaptureToBuffer(Emulator& machine, gpu::CommandProcessor& cp,
                            CaptureBuffer& buffer, const Identity& id) {
    auto* kernel_state = machine.kernel_state();
    std::ostream file(&buffer);
    auto image = std::make_unique<MachineImage>();
    bool attempted = false;
    auto capture = [&](const std::vector<kernel::ThreadRegisterSnapshot>& threads) {
      attempted = true;
      image->ticks = Clock::QueryGuestTickCount();
      image->system_time = Clock::QueryGuestSystemTime();
      if (!machine.audio_system() || !machine.audio_system()->CaptureAudio(image->audio)) {
        XELOGW("State: audio client is busy or unsupported");
        return false;
      }
      if (!cp.CaptureGraphics(image->graphics)) {
        XELOGW("State: graphics capture failed");
        return false;
      }
      if (!kernel_state->object_table()->CaptureImage(image->objects)) {
        XELOGW("State: kernel capture failed");
        return false;
      }
      if (!kernel::WriteThreadRecords(file, threads) ||
          !kernel::WriteKernel(file, image->objects) ||
          !image->Devices<false>(file, uint32_t(id.version >> 32)) || !machine.memory()->WriteSnapshot(file)) {
        XELOGW("State: section write failed");
        return false;
      }
      return true;
    };
    for (unsigned i = 0; i < 12 && !attempted; ++i) {
      if (kernel_state->guest_scheduler()->CaptureGuestRegisters(
              std::chrono::milliseconds(300), image->threads, capture)) return true;
      if (!attempted) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}
// Called only after loading the same executable in a fresh instance and
// before resuming the launch thread. A failure after memory installation must
// abort this instance. Never invoke this against a running title.
inline bool RestoreBeforeDispatch(Emulator& machine, gpu::CommandProcessor& cp,
                                  const std::filesystem::path& path) {
  std::ifstream file;
  auto image = std::make_unique<MachineImage>();
  if (!Open(path, CurrentIdentity(machine), file) || !image->Read(file, cp.CheckpointLayout())) {
    XELOGW("State: invalid or mismatched machine image");
    return false;
  }
  auto* state = machine.kernel_state();
  bool attempted = false;
  auto restore = [&]() {
    SnapshotGate::Stop stopped;
    if (!stopped) return false;
    attempted = true;
    if (!machine.memory()->InstallSnapshotAtBoot(file)) {
      XELOGW("State: memory installation failed");
      return false;
    }
    if (!Clock::RestoreAtBoot(image->ticks, image->system_time)) {
      XELOGW("State: guest clock installation failed");
      return false;
    }
    kernel::KernelImageRestore objects(*state);
    if (!objects.Prepare(image->objects, image->threads)) {
      XELOGW("State: kernel reconstruction failed");
      return false;
    }
    if (!cp.RestoreGraphicsAtBoot(image->graphics)) {
      XELOGW("State: GPU reconstruction failed");
      return false;
    }
    if (!machine.audio_system() ||
        !machine.audio_system()->RestoreAudioAtBoot(image->audio)) {
      XELOGW("State: audio reconstruction failed");
      return false;
    }
    objects.Dispatch();
    return true;
  };
  for (unsigned retry = 0; retry < 12 && !attempted; ++retry) {
    if (state->guest_scheduler()->WithDispatchStopped(
            std::chrono::milliseconds(300), restore)) return true;
    if (!attempted) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}
}  // namespace xe::state
