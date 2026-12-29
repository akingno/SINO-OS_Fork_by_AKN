#include "internal.h"
#include "../sync/irq.h"
#include "../panic.h"
namespace task {
Process kernelProcess;
u32 terminatingDeviceWaits;
static u32 deviceRetryAt;
void noteDeviceRetirement() { deviceRetryAt = ticks + 100; }
bool inThread() { return current && currentThread >= 0; }
bool terminating() { return inThread() && current->life != ProcessLife::Live; }
void* threadIdentity() { return inThread() ? threads[currentThread] : nullptr; }
void heldLock(int delta) {
  auto& t = *threads[currentThread];
  if (delta < 0 && !t.heldLocks) { panic("Mutex count underflow", current->pid, t.index); }
  t.heldLocks += delta;
}
void WaitQueue::remove(Thread& t) {
  if (t.kernelWait != this) { panic("Kernel wait ownership", t.index, 0); }
  if (t.waitPrevious) t.waitPrevious->waitNext = t.waitNext; else head_ = t.waitNext;
  if (t.waitNext) t.waitNext->waitPrevious = t.waitPrevious; else tail_ = t.waitPrevious;
  if (t.deviceWaiting) {
    --t.process->deviceWaiters;
    if (t.process->life == ProcessLife::Terminating) { --terminatingDeviceWaits; }
    t.deviceWaiting = false;
  }
  t.kernelWait = nullptr; t.waitNext = t.waitPrevious = nullptr;
}
bool WaitQueue::wait(u32 observed, u32 deadline, bool device) {
  if (!inThread() || !(sync::readState() & sync::InterruptEnabled)) { panic("Kernel wait context", 0, 0); }
  const auto flags = sync::saveAndDisable();
  auto& t = *threads[currentThread];
  if (epoch_ != observed || (deadline && (i32)(ticks - deadline) >= 0) || (!device && terminating())) {
    sync::restore(flags); return !terminating() || device;
  }
  if (t.kernelWait || t.schedLink.linked() || t.timer.slot) { panic("Kernel wait already linked", t.index, 0); }
  if (device) {
    t.deviceWaiting = true; ++t.process->deviceWaiters;
    if (t.process->life == ProcessLife::Terminating) { ++terminatingDeviceWaits; noteDeviceRetirement(); }
  }
  t.kernelWait = this; t.waitPrevious = tail_; t.waitNext = nullptr;
  if (tail_) tail_->waitNext = &t; else head_ = &t;
  tail_ = &t; t.state = ThreadState::SLEEPING;
  if (deadline) { armTimer(t.timer, deadline, TimerKind::Sleep, &t); }
#ifdef PAVONIS_SHELL_BRIDGE
  ++sleeps_;
#endif
  const auto result = suspendCurrent(device ? SleepClass::Uninterruptible : SleepClass::Interruptible);
  if (t.kernelWait) { remove(t); }
  disarmTimer(t.timer);
  sync::restore(flags);
  return device || result != SleepResult::Terminated;
}
void* WaitQueue::notifyOne() {
  sync::IrqGuard guard;
  ++epoch_;
  if (!head_) { return nullptr; }
  auto& t = *head_; remove(t); disarmTimer(t.timer); enqueueKernelReady(t);
  return &t;
}
void WaitQueue::notifyAll() {
  sync::IrqGuard guard;
  ++epoch_;
  while (head_) {
    auto& t = *head_; remove(t); disarmTimer(t.timer); enqueueKernelReady(t);
  }
}
int startKernel(void (*entry)()) {
  if (kernelProcess.life == ProcessLife::Empty) {
    kernelProcess.life = ProcessLife::Live;
    kernelProcess.schedulingClass = SchedulingClass::Kernel;
    kernelProcess.pid = MaxProcesses + 1;
    kernelProcess.reclaimScore = (i16)ReclaimClass::System;
  }
  Thread* t;
  const int status = reserveThread(kernelProcess, t);
  if (status != S_OK) { return status; }
  t->kernelEntry = entry; t->inKernel = true;
  publishThread(*t); return (int)t->tid;
}
bool deviceExitPending() {
  sync::IrqGuard guard;
  return terminatingDeviceWaits && static_cast<i32>(ticks - deviceRetryAt) < 0;
}
}
