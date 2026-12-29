#ifndef PAVONIS_SYNC_MUTEX_H
#define PAVONIS_SYNC_MUTEX_H
#include "../task/kernel_wait.h"
namespace sync {
class Mutex {
  void* owner_;
  task::WaitQueue waiters_;
public:
  bool lock(bool interruptible = true);
  void unlock();
  bool locked() const { return owner_ != nullptr; }
  bool owned() const { return owner_ && owner_ == task::threadIdentity(); }
};
class Lock {
  Mutex* mutex_;
public:
  explicit Lock(Mutex& mutex, bool interruptible = true) : mutex_(mutex.lock(interruptible) ? &mutex : nullptr) {}
  ~Lock() { if (mutex_) mutex_->unlock(); }
  explicit operator bool() const { return mutex_ != nullptr; }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};
}
#endif
