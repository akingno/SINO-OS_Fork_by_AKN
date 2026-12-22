#include "internal.h"
#include "../lib/kstring.h"
#include "../panic.h"

namespace task {
int Thread::prepare() {
  if (schedLink.linked() || memoryWatch.link.linked() || waitOp != WaitReason::NONE ||
      timer.slot || waitNotified || joinObject || joinTarget || joiner || stackTop || kernelStack.top()) {
    panic("Reinitialize owned thread", index, timer.slot);
  }
  memset(this, 0, sizeof(*this));
  return kernelStack.allocate();
}
void Thread::initialize(Process* owner, u32 slot, u32 entry, u32 top, u32 initialBytes, u32 token, u32 record) {
  if (!kernelStack.top()) { panic("Initialize thread without stack", slot, 0); }
  process = owner;
  index = slot;
  stackTop = top;
  tid = token;
  joinObject = record;
  state = ThreadState::READY;
  firstDispatch = true;
  auto& frame = *reinterpret_cast<UserFrame*>(kernelStack.top() - sizeof(UserFrame));
  frame = {};
  frame.frame.eip = entry;
  frame.frame.cs = 0x1b;
  frame.frame.eflags = 0x202;
  frame.useresp = top - initialBytes;
  frame.ss = 0x23;
  enqueueReady(*this);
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
  if (joinObject) {
    const u32 object = joinObject;
    joinObject = 0;
    object_unref((int)object - 1);
  }
  joiner = nullptr;
}
}
