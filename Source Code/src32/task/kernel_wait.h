#ifndef PAVONIS_TASK_KERNEL_WAIT_H
#define PAVONIS_TASK_KERNEL_WAIT_H
#include "../types.h"
namespace task {
struct Thread;
class WaitQueue {
  Thread* head_;
  Thread* tail_;
  u32 epoch_;
#ifdef PAVONIS_SHELL_BRIDGE
  u32 sleeps_;
#endif
public:
#ifdef PAVONIS_SHELL_BRIDGE
  u32 sleeps() const { return sleeps_; }
#endif
  u32 epoch() const { return epoch_; }
  bool wait(u32 observed, u32 deadline = 0, bool device = false);
  void notifyAll();
  void* notifyOne();
  void remove(Thread& thread);
};
bool inThread();
bool terminating();
void* threadIdentity();
void heldLock(int delta);
int startKernel(void (*entry)());
void waitForProcessCleanup(u32 pid);
#if PAVONIS_HP
bool usersGone();
#endif
bool deviceExitPending();
void noteDeviceRetirement();
}
#endif
