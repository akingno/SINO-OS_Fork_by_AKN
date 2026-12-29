#include "internal.h"
#include "../lib/kstring.h"
#include "../panic.h"
#include "../identifiers.h"
#include "../mm/kmalloc.h"
#include "../mm/page.h"
#include "../sync/irq.h"
#include "../klog.h"

namespace task {
Thread* threads[GlobalThreads];
static ids::IdentityPool<GlobalThreads, ThreadSlotBits, ThreadGenerationLimit> threadIds;
int reserveThread(Process& owner, Thread*& result) {
  result = nullptr;
  if (owner.threadCount >= MaxThreads) { return S_LIMIT; }
  const int slot = threadIds.reserve();
  if (slot < 0) { ++identifier_stats.threadLimits; return S_LIMIT; }
  auto* t = static_cast<Thread*>(kmalloc(sizeof(Thread)));
  if (!t) { threadIds.abort(slot); return S_NOMEM; }
  memset(t, 0, sizeof(*t));
  const int status = t->prepare();
  if (status != S_OK) { kfree(t); threadIds.abort(slot); return status; }
  t->process = &owner; t->index = slot;
  t->processNext = owner.thread.first;
  if (owner.thread.first) { owner.thread.first->processPrevious = t; }
  owner.thread.first = t; ++owner.threadCount;
  owner.lowStackPages += t->kernelStack.lowPageCount();
  owner.kernelStackPages += KernelStack::UsablePages;
  threads[slot] = t; result = t; return S_OK;
}
void parkJob(Thread& t) {
  sync::IrqGuard guard;
  if (t.inKernel || t.heldLocks || !t.process->parked.push(t)) {
    panic("Unsafe job park", t.process->pid, t.tid);
  }
  t.state = ThreadState::BLOCKED;
#ifdef PAVONIS_SHELL_BRIDGE
  if (t.process->stopProbe) { pr_debug("PAUSE parked\n"); }
#endif
}
void publishThread(Thread& t) {
  t.tid = threadIds.commit(t.index);
  if (!t.tid) { panic("Thread identity publication", t.index, 0); }
  ++identifier_stats.threads;
  if (t.process == &kernelProcess) { ++identifier_stats.kernelThreads; }
  threadPublished(t);
  t.firstDispatch = true;
#ifdef PAVONIS_SHELL_BRIDGE
  if (t.process->stopOnPublish) {
    t.process->stopOnPublish = false;
    setGroupStopped(t.process->sessionId, t.process->group_id, true);
  }
#endif
  if (t.process->jobStopped) { parkJob(t); }
  else { enqueueReady(t); }
}
Thread* lookupThread(u32 tid) {
  const int slot = threadIds.lookup(tid);
  return slot < 0 ? nullptr : threads[slot];
}
void releaseThreadStack(Thread& t) {
  t.process->lowStackPages -= t.kernelStack.lowPageCount();
  if (t.kernelStack.top()) { t.process->kernelStackPages -= KernelStack::UsablePages; }
  t.kernelStack.release();
}
void releaseThread(Thread& t) {
  t.process->retiredCycles += t.runCycles; t.runCycles = 0;
  if (t.inKernel || t.heldLocks || t.kernelWait || t.schedLink.linked() || t.timer.slot ||
      t.joinTarget || t.joiner || t.memory.active()) { panic("Release owned thread", t.index, t.tid); }
  releaseThreadStack(t);
  auto& owner = *t.process;
  if (t.processPrevious) { t.processPrevious->processNext = t.processNext; }
  else { owner.thread.first = t.processNext; }
  if (t.processNext) { t.processNext->processPrevious = t.processPrevious; }
  if (owner.mainThread == &t) { owner.mainThread = nullptr; }
  --owner.threadCount;
  const bool released = t.tid ? threadIds.release(t.tid) : threadIds.abort(t.index);
  if (!released) { panic("Release thread identity", t.index, t.tid); }
  threads[t.index] = nullptr;
  kfree(&t);
}

int Thread::prepare() {
  if (schedLink.linked() || memoryWatch.link.linked() || waitOp != WaitReason::NONE ||
      timer.slot || waitNotified || joinable || joinTarget || joiner || stackTop || kernelStack.top()) {
    panic("Reinitialize owned thread", index, timer.slot);
  }
  return kernelStack.allocate();
}
void threadStorageSelfTest() {
  auto* storage = static_cast<Process*>(kmalloc(sizeof(Process)));
  if (!storage) { panic("Thread accounting test storage", 0, 0); }
  memset(storage, 0, sizeof(*storage));
  Process& owner = *storage;
  Thread* thread;
  const bool high = mm::page_pool_high().free >= KernelStack::UsablePages;
  if (reserveThread(owner, thread) != S_OK || owner.threadCount != 1 ||
      owner.kernelStackPages != KernelStack::UsablePages ||
      owner.lowStackPages != (high ? 0u : KernelStack::UsablePages)) {
    panic("Thread physical stack accounting", owner.lowStackPages, owner.kernelStackPages);
  }
  releaseThread(*thread);
  if (owner.threadCount || owner.thread.first || owner.kernelStackPages || owner.lowStackPages) {
    panic("Thread physical stack release", owner.lowStackPages, owner.kernelStackPages);
  }
  kfree(storage);
  pr_debug("TASK physical stack accounting self-check passed\n");
}
void Thread::initialize(u32 entry, u32 top, u32 initialBytes, bool canJoin) {
  if (!kernelStack.top()) { panic("Initialize thread without stack", index, 0); }
  stackTop = top;
  joinable = canJoin;
  state = ThreadState::READY;
  firstDispatch = true;
  auto& frame = *reinterpret_cast<UserFrame*>(kernelStack.top() - sizeof(UserFrame));
  frame = {};
  frame.frame.eip = entry;
  frame.frame.cs = 0x1b;
  frame.frame.eflags = 0x202;
  frame.useresp = top - initialBytes;
  frame.ss = 0x23;
  publishThread(*this);
}
int Thread::waitExpired(u32 now) const {
  return waitTimed && (i32)(now - waitDeadline) >= 0;
}
void Thread::releaseJoinClaim() {
  if (joinTarget) {
    if (joinTarget->joiner == this) { joinTarget->joiner = nullptr; }
    joinTarget = nullptr;
  }
}
void Thread::dropJoinRecord() {
  joinable = false;
  joiner = nullptr;
}
}
