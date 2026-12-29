#ifndef PAVONIS_VFS_SYNCHRONIZATION_H
#define PAVONIS_VFS_SYNCHRONIZATION_H
#include "../types.h"
#ifdef PAVONIS_VFS_HOST
namespace vfs::detail {
// Cooperative host adapter: scheduling only at explicit backend/wait points,
// matching the non-preemptible single-CPU kernel contract.
class WaitQueue {
  u32 epoch_ = 0;
public:
  u32 epoch() const { return epoch_; }
  bool wait(u32);
  void notifyAll() { ++epoch_; }
};
class Mutex {
  void* owner_ = nullptr;
  struct Waiter { void* thread; Waiter* next; };
  Waiter* head_ = nullptr;
  Waiter* tail_ = nullptr;
public:
  bool lock(bool interruptible = true);
  void unlock();
  bool owned() const;
  bool locked() const { return owner_ != nullptr; }
};
bool cancelled();
}
#else
#include "../sync/mutex.h"
namespace vfs::detail {
using Mutex = sync::Mutex;
using WaitQueue = task::WaitQueue;
inline bool cancelled() { return task::terminating(); }
}
#endif
namespace vfs::detail {
#ifdef PAVONIS_VFS_HOST
class Lock {
  Mutex* mutex_;
public:
  explicit Lock(Mutex& m) : mutex_(m.lock() ? &m : nullptr) {}
  ~Lock() { if (mutex_) mutex_->unlock(); }
  explicit operator bool() const { return mutex_ != nullptr; }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};
#else
using Lock = sync::Lock;
#endif
}
#endif
