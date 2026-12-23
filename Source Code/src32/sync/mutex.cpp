#include "mutex.h"
#include "irq.h"
#include "../panic.h"
namespace sync {
bool Mutex::lock(bool interruptible) {
  if (!(readState() & InterruptEnabled) || !task::inThread()) { panic("Mutex outside sleepable thread", 0, 0); }
  if (owned()) { panic("Recursive mutex", 0, 0); }
  for (;;) {
    u32 epoch;
    {
      IrqGuard guard;
      // A handoff owns the mutex before the waiter resumes. Cancellation must
      // pass that ownership on, never strand it on a terminating thread.
      if (owned()) {
        task::heldLock(1);
        if (interruptible && task::terminating()) { unlock(); return false; }
        return true;
      }
      if (interruptible && task::terminating()) { return false; }
      if (!owner_) { owner_ = task::threadIdentity(); task::heldLock(1); return true; }
      epoch = waiters_.epoch();
    }
    waiters_.wait(epoch, 0, !interruptible);
  }
}
void Mutex::unlock() {
  IrqGuard guard;
  if (!owned()) { panic("Mutex owner mismatch", 0, 0); }
  task::heldLock(-1); owner_ = waiters_.notifyOne();
}
}
