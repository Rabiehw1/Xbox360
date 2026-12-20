// Released under the BSD license. See LICENSE in the root for details.
#pragma once

#include "xenia/kernel/kernel_image_capture.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/guest_scheduler.h"
#include "xenia/kernel/thread_register_snapshot.h"
#include "xenia/vfs/virtual_file_system.h"

namespace xe::kernel {

// Used only in the freshly launched, still suspended title. The live machine
// must never be reused after a failed boot. Never dispatch an incomplete graph.
class KernelImageRestore {
  using Type = XObject::Type;
  using Ref = object_ref<XObject>;
  KernelState& state_;
  util::ObjectTable& table_;
  std::vector<Ref> objects_;
  std::vector<XThread*> ready_;

  static bool Matches(const ObjectImage& entry, XObject& candidate) {
    if (entry.type != uint32_t(candidate.type()) ||
        entry.body != candidate.guest_object() ||
        entry.handles.empty() || candidate.handles().empty()) return false;
    if (candidate.type() == Type::Thread) {
      auto& thread = static_cast<XThread&>(candidate);
      return entry.payload.size() == 28 &&
             thread.thread_id() == entry.payload[0] &&
             thread.pcr_ptr() == entry.payload[13];
    }
    return entry.body || candidate.handle() == entry.handles.front().value;
  }

  XObject* Construct(const ObjectImage& entry) {
    auto& p = entry.payload;
    const bool host = (entry.flags & 1) != 0;
    switch (Type(entry.type)) {
      case Type::Event: return new XEvent(&state_, host);
      case Type::Mutant: return new XMutant(&state_, host);
      case Type::Semaphore: return new XSemaphore(&state_, host);
      case Type::IOCompletion: return new XIOCompletion(&state_);
      case Type::NotifyListener: return new XNotifyListener(&state_);
      case Type::Timer: return new XTimer(&state_, host);
      case Type::File: {
        if (p.size() < 8 || entry.path.empty() ||
            entry.path.find("..") != std::string::npos) return nullptr;
        auto* source = state_.file_system()->ResolvePath(entry.path);
        vfs::File* file = nullptr;
        if (!source || source->absolute_path() != entry.path ||
            XFAILED(source->Open(p[2], &file)) || !file) return nullptr;
        return new XFile(&state_, file, p[3] != 0, p[4] != 0, p[5] != 0);
      }
      case Type::Socket: return OfflineImage::MakeSocket(state_);
      case Type::Session: return OfflineImage::MakeSession(state_);
      case Type::Thread: {
        if (p.size() != 28 || !p[1] || p[2] || !entry.body ||
            (p[9] && p[9] != state_.GetTitleProcess())) return nullptr;
        auto* t = new XThread(&state_, p[4], p[5], p[6], p[7], p[8],
                              true, false, p[9]);
        t->ReleaseThreadId();
        t->thread_id_ = p[0];
        return t;
      }
      default: return nullptr;
    }
  }

  bool InitThread(XThread& t, const ObjectImage& entry) {
    auto& p = entry.payload;
    if (p.size() != 28 || p[0] != t.thread_id_ ||
        p[1] != unsigned(t.is_guest_thread())) return false;
    if (!p[1]) return t.pcr_address_ == p[13];
    if (state_.memory()->QueryRangeAccess(entry.body, sizeof(X_KTHREAD)) ==
        memory::PageAccess::kNoAccess) return false;
    auto* k = t.guest_object<X_KTHREAD>();
    if (k->thread_id != p[0] || k->current_cpu >= 6) return false;
    if (t.main_thread_) {
      return p[3] && t.pcr_address_ == p[13] && t.stack_base_ == p[16] &&
             t.stack_limit_ == p[17];
    }
    t.tls_static_address_ = p[10];
    t.tls_dynamic_address_ = p[11];
    t.tls_total_size_ = p[12];
    t.pcr_address_ = p[13];
    t.stack_alloc_base_ = p[14];
    t.stack_alloc_size_ = p[15];
    t.stack_base_ = p[16];
    t.stack_limit_ = p[17];
    if (!p[3]) {
      if (k->thread_state != KTHREAD_STATE_TERMINATED) return false;
      t.fiber_exit_event_ = threading::Event::CreateManualResetEvent(true);
      return bool(t.fiber_exit_event_);
    }
    if ((p[0] >> 24) != 0xf9 || state_.threads_by_id_.count(p[0]) ||
        !state_.title_thread_ids_.Reserve(p[0])) return false;
    t.thread_id_released_.store(false);
    state_.threads_by_id_[p[0]] = &t;
    t.thread_state_ = new cpu::ThreadState(state_.processor(), t.thread_id_,
                                           t.stack_base_, t.pcr_address_);
    t.thread_state_->context()->kernel_state = &state_;
    return t.CreateGuestFiber();
  }

  bool Bind(const KernelImage& image) {
    auto existing = table_.GetAllObjects();
    XELOGW("State: fresh objects={} snapshot={}", existing.size(), image.objects.size());
    for (const auto& e : image.objects) {
      if (e.type == uint32_t(Type::Thread) && e.payload.size() == 28)
        XELOGW("State thread {:08X} guest={} main={} running={} handle={:08X} body={:08X}",
               e.payload[0], e.payload[1], e.payload[2], e.payload[3],
               e.handles.empty() ? 0u : e.handles.front().value, e.body);
    }
    objects_.resize(image.objects.size());
    for (auto& obj : existing) {
      size_t i = 0;
      for (; i < objects_.size(); ++i) {
        if (!objects_[i] && Matches(image.objects[i], *obj.get())) {
          objects_[i] = obj;
          break;
        }
      }
      if (i == objects_.size()) {
        XELOGW("State: unmatched boot object type {} handle={:08X} body={:08X}",
               uint32_t(obj->type()), obj->handle(), obj->guest_object());
        return false;
      }
    }
    std::unordered_set<uint32_t> bodies;
    for (size_t i = 0; i < objects_.size(); ++i) {
      const auto& record = image.objects[i];
      if (record.handles.empty() || ((record.flags & 2) &&
          (!record.body || !bodies.insert(record.body).second))) return false;
      if (objects_[i]) continue;
      objects_[i].reset(Construct(record));
      if (!objects_[i]) {
        XELOGW("State: unhandled guest object type {} handle={:08X} body={:08X}",
               record.type, record.handles.front().value, record.body);
        return false;
      }
    }
    // All old and temporary handles are pinned by objects_.
    XELOGW("State: resetting object table");
    table_.Reset();
    table_.name_table_.clear();
    if ((image.guest_capacity && !table_.Resize(image.guest_capacity, false)) ||
        (image.host_capacity && !table_.Resize(image.host_capacity, true)))
      return false;
    table_.last_free_entry_ = image.next_guest;
    table_.last_free_host_entry_ = image.next_host;
    for (size_t i = 0; i < objects_.size(); ++i) {
      const auto& record = image.objects[i];
      auto* object = objects_[i].get();
      object->guest_object_ptr_ = record.body;
      object->guest_object_type_ptr_.store(record.body_type);
      object->host_object_ = (record.flags & 1) != 0;
      object->allocated_guest_object_ = (record.flags & 2) != 0;
      if (object->allocated_guest_object_)
        table_.allocated_bodies_[record.body] = object;
      object->name_ = record.name;
      for (auto h : record.handles) {
        auto* slot = table_.LookupTableInLock(h.value);
        if (!slot || slot->object) {
          XELOGW("State: bad handle {:08X}", h.value);
          return false;
        }
        object->Retain();
        slot->object = object;
        slot->handle_ref_count = int(h.references);
        object->handles_.push_back(h.value);
      }
      if (!record.name.empty() &&
          XFAILED(table_.AddNameMapping(record.name, object->handle()))) return false;
    }
    return true;
  }

  bool SetState(XObject& object, const ObjectImage& entry) {
    auto& p = entry.payload;
    auto fill = [&](CooperativeWaiterFifo& fifo) {
      for (auto id : entry.waiters) {
        auto thread = state_.GetThreadByID(id);
        if (!thread) return false;
        fifo.Add(thread.get());
      }
      return true;
    };
    switch (object.type()) {
      case Type::Socket: return OfflineImage::RestoreSocket(object, p);
      case Type::Session: return OfflineImage::RestoreSession(object, p);
      case Type::Thread: return true;
      case Type::Event: {
        if (p.size() != 2) return false;
        auto& e = static_cast<XEvent&>(object);
        if (!e.event_) {
          e.manual_reset_ = p[0] != 0;
          e.event_ = e.manual_reset_ ? threading::Event::CreateManualResetEvent(false)
                                     : threading::Event::CreateAutoResetEvent(false);
        }
        if (!e.event_ || e.manual_reset_ != bool(p[0])) return false;
        e.host_signaled_ = p[1] != 0;
        if (e.host_signaled_) e.event_->Set();
        else e.event_->Reset();
        return fill(e.waiters_);
      }
      case Type::Semaphore: {
        if (p.size() != 2 || !p[1] || p[0] > p[1] || p[1] > INT32_MAX)
          return false;
        auto& sem = static_cast<XSemaphore&>(object);
        sem.host_count_ = int32_t(p[0]);
        sem.maximum_count_ = p[1];
        sem.semaphore_ = threading::Semaphore::Create(int32_t(p[0]), int32_t(p[1]));
        return sem.semaphore_ && fill(sem.waiters_);
      }
      case Type::Mutant: {
        if (p.size() != 2) return false;
        auto& m = static_cast<XMutant&>(object);
        auto owner = state_.GetThreadByID(p[0]);
        if (p[0] && !owner) return false;
        m.owning_thread_.store(owner.get());
        m.recursion_count_ = p[1];
        m.free_signal_ = threading::Semaphore::Create(owner ? 0 : 1, 1);
        return m.free_signal_ && fill(m.waiters_);
      }
      case Type::File: {
        if (p.size() < 8 || p.size() % 2) return false;
        auto& f = static_cast<XFile&>(object);
        if (entry.path != f.entry()->absolute_path() || f.file_access() != p[2])
          return false;
        f.set_position(uint64_t(p[0]) | (uint64_t(p[1]) << 32));
        f.find_index_ = p[6];
        f.find_pattern_ = entry.search_pattern;
        if (!f.find_pattern_.empty()) f.find_engine_.SetRule(f.find_pattern_);
        if (p[7]) f.async_event_->Set();
        else f.async_event_->Reset();
        f.completion_ports_.clear();
        for (size_t j = 8; j < p.size(); j += 2) {
          auto port = table_.LookupObject<XIOCompletion>(p[j + 1]);
          if (!port || port->type() != Type::IOCompletion) return false;
          f.completion_ports_.emplace_back(p[j], std::move(port));
        }
        return true;
      }
      case Type::IOCompletion: {
        if (p.size() % 4 || p.size() > 4096) return false;
        auto& port = static_cast<XIOCompletion&>(object);
        if (!port.notifications_.empty()) return false;
        for (size_t j = 0; j < p.size(); j += 4) {
          XIOCompletion::IONotification item{p[j], p[j+1], p[j+2], p[j+3]};
          port.QueueNotification(item);
        }
        return true;
      }
      case Type::NotifyListener: {
        if (p.size() < 5 || (p.size() - 5) % 3) return false;
        auto& n = static_cast<XNotifyListener&>(object);
        if (!n.wait_handle_) n.Initialize(uint64_t(p[0]) | (uint64_t(p[1]) << 32),
                                          p[2], p[3]);
        n.notifications_.clear();
        for (size_t j = 5; j < p.size(); j += 3)
          n.notifications_[p[j]] = {p[j + 1], p[j + 2]};
        if (p[4]) n.wait_handle_->Set();
        else n.wait_handle_->Reset();
        return true;
      }
      case Type::Timer: {
        if (p.size() != 11 || p[0] > 1 || (p[2] && p[6] && !p[10]) ||
            (p[10] && !p[9])) return false;
        auto& timer = static_cast<XTimer&>(object);
        if (!timer.timer_) timer.Initialize(p[0]);
        if (timer.timer_type_ != p[0]) return false;
        const uint64_t ms = (uint64_t(p[4]) << 32) | p[3];
        if (ms > INT64_MAX / 10000 ||
            (p[9] && state_.memory()->QueryRangeAccess(p[9], XAPC::kSize) ==
                         memory::PageAccess::kNoAccess)) return false;
        timer.apc_ptr_ = p[9];
        if (p[10]) {
          timer.apc_thread_ = state_.GetThreadByID(p[10]);
          if (!timer.apc_thread_) return false;
        }
        if (p[2] && XFAILED(timer.Arm(-int64_t(ms) * 10000, p[5], p[6], p[7],
                                      p[8], true))) return false;
        if (p[1]) timer.signal_->Set();
        else timer.signal_->Reset();
        return true;
      }
      case Type::Device:
      case Type::Module: return true;
      default: return false;
    }
  }

 public:
  explicit KernelImageRestore(KernelState& state)
      : state_(state), table_(*state.object_table()) {}

  bool Prepare(const KernelImage& image,
               const std::vector<ThreadRegisterSnapshot>& records) {
    auto lock = xe::global_critical_region::TryAcquire();
    if (!lock.owns_lock() || !Bind(image)) return false;
    XELOGW("State: bound objects");
    std::unordered_set<uint32_t> running;
    for (size_t i = 0; i < objects_.size(); ++i) {
      if (objects_[i]->type() != Type::Thread) continue;
      auto& t = *static_cast<XThread*>(objects_[i].get());
      const auto& record = image.objects[i];
      if (!InitThread(t, record)) {
        XELOGW("State: failed to bind thread {:08X}", t.thread_id());
        return false;
      }
      const auto& p = record.payload;
      if (!p[1] || !p[3]) continue;
      if (!running.insert(p[0]).second || p[18] > 31 || p[19] > 31) return false;
      t.priority_ = int32_t(p[18]);
      t.base_priority_ = int32_t(p[19]);
      t.boost_amount_ = int32_t(p[20]);
      t.scheduler_links_.preempted = p[25] != 0;
    }
    for (size_t i = 0; i < objects_.size(); ++i) {
      if (!SetState(*objects_[i].get(), image.objects[i])) {
        XELOGW("State: failed to bind object type {}", image.objects[i].type);
        return false;
      }
    }
    XELOGW("State: bound threads and dependencies");
    for (auto& record : records) {
      if (!running.erase(record.thread_id)) return false;
      auto thread = state_.GetThreadByID(record.thread_id);
      if (!thread || !thread->PrepareContinuation(record)) {
        XELOGW("State: failed continuation {:08X}", record.thread_id);
        return false;
      }
      ready_.push_back(thread.get());
    }
    return running.empty() && !ready_.empty();
  }

  void Dispatch() {
    XELOGW("State: dispatching {} restored threads", ready_.size());
    for (auto* thread : ready_) {
      state_.guest_scheduler()->MarkReady(thread);
    }
  }
};
}  // namespace xe::kernel
