#ifndef SINO_LEGACY_LOCK_H
#define SINO_LEGACY_LOCK_H
#include "../sync/mutex.h"
#include "../panic.h"
namespace legacy {
extern sync::Mutex volumeMutex;
extern bool threaded;
// Nested helpers join the caller's volume transaction; Mutex itself is never
// recursively acquired. Before init, vfs_init is the sole bootstrap mutator.
class VolumeScope {
  bool acquired_, valid_;
public:
  explicit VolumeScope(bool enter = true) : acquired_(false), valid_(true) {
    if (!enter || !threaded || volumeMutex.owned()) return;
    if (!task::inThread()) { panic("Volume mutation outside thread", 0, 0); }
    valid_ = acquired_ = volumeMutex.lock();
  }
  ~VolumeScope() { if (acquired_) volumeMutex.unlock(); }
  explicit operator bool() const { return valid_; }
};
}
#endif
