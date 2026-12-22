#include "mutex.h"
#include "irq.h"
#include "../panic.h"
namespace sync {
bool Mutex::lock() {
  if (!(readState() & InterruptEnabled) || !task::inThread()) { panic("Mutex outside sleepable thread", 0, 0); }
  if (owned()) { panic("Recursive mutex", 0, 0); }
  for (;;) {
    u32 epoch;
    {
      IrqGuard guard;
      if (task::terminating()) { return false; }
      if (!owner_) { owner_ = task::threadIdentity(); task::heldLock(1); return true; }
      epoch = waiters_.epoch();
    }
    if (!waiters_.wait(epoch)) { return false; }
  }
}
void Mutex::unlock() {
  IrqGuard guard;
  if (!owned()) { panic("Mutex owner mismatch", 0, 0); }
  task::heldLock(-1); owner_ = nullptr; waiters_.notifyAll();
}
}
