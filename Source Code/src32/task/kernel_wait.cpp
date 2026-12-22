#include "internal.h"
#include "../sync/irq.h"
#include "../panic.h"
namespace task {
Process kernelProcess;
bool inThread() { return current && currentThread >= 0; }
bool terminating() { return inThread() && current->life != ProcessLife::Live; }
void* threadIdentity() { return inThread() ? &current->thread[currentThread] : nullptr; }
void heldLock(int delta) {
  auto& t = current->thread[currentThread];
  if (delta < 0 && !t.heldLocks) { panic("Mutex count underflow", current->pid, t.index); }
  t.heldLocks += delta;
}
void WaitQueue::remove(Thread& t) {
  if (t.kernelWait != this) { panic("Kernel wait ownership", t.index, 0); }
  if (t.waitPrevious) t.waitPrevious->waitNext = t.waitNext; else head_ = t.waitNext;
  if (t.waitNext) t.waitNext->waitPrevious = t.waitPrevious; else tail_ = t.waitPrevious;
  t.kernelWait = nullptr; t.waitNext = t.waitPrevious = nullptr;
}
bool WaitQueue::wait(u32 observed, u32 deadline, bool device) {
  if (!inThread() || !(sync::readState() & sync::InterruptEnabled)) { panic("Kernel wait context", 0, 0); }
  const auto flags = sync::saveAndDisable();
  auto& t = current->thread[currentThread];
  if (epoch_ != observed || (deadline && (i32)(ticks - deadline) >= 0) || (!device && terminating())) {
    sync::restore(flags); return !terminating() || device;
  }
  if (t.kernelWait || t.schedLink.linked() || t.timer.slot) { panic("Kernel wait already linked", t.index, 0); }
  t.kernelWait = this; t.waitPrevious = tail_; t.waitNext = nullptr;
  if (tail_) tail_->waitNext = &t; else head_ = &t;
  tail_ = &t; t.state = ThreadState::SLEEPING;
  if (deadline) { armTimer(t.timer, deadline, TimerKind::Sleep, &t); }
  const auto result = suspendCurrent(device ? SleepClass::Uninterruptible : SleepClass::Interruptible);
  if (t.kernelWait) { remove(t); }
  disarmTimer(t.timer);
  sync::restore(flags);
  return device || result != SleepResult::Terminated;
}
void WaitQueue::notifyAll() {
  sync::IrqGuard guard;
  ++epoch_;
  while (head_) {
    auto& t = *head_; remove(t); disarmTimer(t.timer); enqueueReady(t);
  }
}
int startKernel(void (*entry)()) {
  if (kernelProcess.life == ProcessLife::Empty) {
    kernelProcess.life = ProcessLife::Live;
    kernelProcess.pid = MaxProcesses + 1;
    kernelProcess.reclaim_priority = (i16)ReclaimClass::System;
  }
  for (u32 i = 0; i < MaxThreads; ++i) {
    auto& t = kernelProcess.thread[i];
    if (t.state != ThreadState::UNUSED || t.kernelStack.top()) { continue; }
    const int status = t.prepare(); if (status < 0) { return status; }
    t.process = &kernelProcess; t.index = i; t.kernelEntry = entry;
    t.firstDispatch = true; t.inKernel = true; enqueueReady(t); return (int)i;
  }
  return S_LIMIT;
}
bool deviceExitPending() {
  if (!terminatingProcesses) { return false; }
  for (const auto& p : processes) if (p.life == ProcessLife::Terminating) {
    for (const auto& t : p.thread) if (t.inKernel && t.sleepClass == SleepClass::Uninterruptible &&
        t.kernelWait) { return true; }
  }
  return false;
}
}
