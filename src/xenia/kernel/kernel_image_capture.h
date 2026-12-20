// Released under the BSD license. See LICENSE in the root for details.
#pragma once
#include "xenia/base/clock.h"
#include "xenia/kernel/kernel_image.h"
#include "xenia/kernel/offline_image.h"
#include "xenia/kernel/xevent.h"
#include "xenia/kernel/xfile.h"
#include "xenia/kernel/xiocompletion.h"
#include "xenia/kernel/xmutant.h"
#include "xenia/kernel/xnotifylistener.h"
#include "xenia/kernel/xsemaphore.h"
#include "xenia/kernel/xthread.h"
#include "xenia/kernel/xtimer.h"

namespace xe::kernel {
class KernelImageCapture {
 public:
  static bool Capture(XObject& object, ObjectImage& dest) {
    using Type = XObject::Type;
    static_assert(uint32_t(Type::Device) == 14 && uint32_t(Type::Socket) == 10);
    dest.type = uint32_t(object.type());
    dest.body = object.guest_object();
    dest.body_type = object.guest_object_type();
    dest.flags = unsigned(object.is_host_object()) |
                 (unsigned(object.allocated_guest_object()) << 1);
    dest.name = object.name();
    auto& data = dest.payload;
    auto fifo = [&](CooperativeWaiterFifo& queue) {
      std::unique_lock lock(queue.lock_, std::try_to_lock);
      if (!lock) return false;
      for (auto* t : queue.waiters_) dest.waiters.push_back(t->thread_id());
      return true;
    };
    switch (object.type()) {
      case Type::Socket: return OfflineImage::CaptureSocket(object, data);
      case Type::Session: return OfflineImage::CaptureSession(object, data);
      case Type::Thread: {
        auto& t = static_cast<XThread&>(object);
        auto& p = t.creation_params_;
        auto& links = t.scheduler_links_;
        if (t.posted_io_.load() || t.active_fiber_ ||
            !t.exception_dispatches_.empty()) return false;
        data = {t.thread_id_, t.guest_thread_, t.main_thread_, t.running_,
                p.stack_size, p.xapi_thread_startup, p.start_address,
                p.start_context, p.creation_flags, p.guest_process,
                t.tls_static_address_, t.tls_dynamic_address_, t.tls_total_size_,
                t.pcr_address_, t.stack_alloc_base_, t.stack_alloc_size_,
                t.stack_base_, t.stack_limit_, uint32_t(t.priority_),
                uint32_t(t.base_priority_), uint32_t(t.boost_amount_),
                uint32_t(links.cpu), links.queued, links.blocked, links.suspended,
                links.preempted, links.has_run,
                links.ready_next ? links.ready_next->thread_id() : 0u};
        return true;
      }
      case Type::Event: {
        auto& e = static_cast<XEvent&>(object);
        data = {e.manual_reset_, e.host_signaled_};
        return fifo(e.waiters_);
      }
      case Type::Semaphore: {
        auto& s = static_cast<XSemaphore&>(object);
        data = {uint32_t(s.host_count_), s.maximum_count_};
        return fifo(s.waiters_);
      }
      case Type::Mutant: {
        auto& m = static_cast<XMutant&>(object);
        auto* owner = m.owning_thread_.load();
        data = {owner ? owner->thread_id() : 0u, m.recursion_count_};
        return fifo(m.waiters_);
      }
      case Type::Timer: {
        auto& timer = static_cast<XTimer&>(object);
        std::unique_lock lock(timer.timer_lock_, std::try_to_lock);
        if (!lock || !timer.signal_) return false;
        const uint64_t expiry = timer.expiry_ms_.load();
        const uint64_t now = Clock::QueryHostUptimeMillis();
        const uint64_t remaining = expiry > now ? expiry - now : 0;
        data = {timer.timer_type_, timer.IsSignaled(), expiry != 0,
                uint32_t(remaining), uint32_t(remaining >> 32),
                timer.period_, timer.routine_, timer.routine_arg_, timer.dpc_,
                timer.apc_ptr_, timer.apc_thread_ ? timer.apc_thread_->thread_id() : 0u};
        return true;
      }
      case Type::File: {
        auto& f = static_cast<XFile&>(object);
        std::unique_lock guard(f.completion_port_lock_, std::try_to_lock);
        std::unique_lock file_lock(f.file_lock_, std::try_to_lock);
        if (!guard || !file_lock || !f.file() || !f.entry() ||
            f.find_index_ > UINT32_MAX) return false;
        dest.search_pattern = f.find_pattern_;
        dest.path = f.entry()->absolute_path();
        const uint64_t pos = f.position();
        data = {uint32_t(pos), uint32_t(pos >> 32), f.file_access(),
                f.is_synchronous_, f.is_alertable_, f.is_buffered_,
                uint32_t(f.find_index_), uint32_t(f.async_event_->Query().state)};
        for (auto& [id, port] : f.completion_ports_) {
          if (!port || port->handles().empty()) return false;
          data.push_back(id);
          data.push_back(port->handle());
        }
        return true;
      }
      case Type::IOCompletion: {
        auto& port = static_cast<XIOCompletion&>(object);
        std::unique_lock guard(port.notification_lock_, std::try_to_lock);
        if (!guard) return false;
        auto pending = port.notifications_;
        while (!pending.empty()) {
          auto& item = pending.front();
          data.insert(data.end(), {item.key_context, item.apc_context,
                                   item.status, item.num_bytes});
          pending.pop();
        }
        return true;
      }
      case Type::NotifyListener: {
        auto& n = static_cast<XNotifyListener&>(object);
        if (!n.wait_handle_) return false;
        data = {uint32_t(n.mask_), uint32_t(n.mask_ >> 32), n.is_system_,
                n.max_version_, uint32_t(n.wait_handle_->Query().state)};
        for (auto& [key, item] : n.notifications_)
          data.insert(data.end(), {key, item.first, item.second});
        return true;
      }
      // Module and device implementations are owned by the new machine.
      // Only their guest identities may be matched to these records.
      case Type::Module:
      case Type::Device:
        return true;
      default:
        return false;
    }
  }
};
}  // namespace xe::kernel
