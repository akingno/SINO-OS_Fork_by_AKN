#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdlib>
#include "synchronization.h"
#include "../../../src32/vfs/synchronization.h"
namespace {
struct Task { void* fiber; host_sync::Entry entry; void* argument; bool done, cancelled; unsigned locks; };
Task tasks[16]{};
int count = 0, current = -1;
void* main_fiber;
unsigned main_locks, waits;
void* identity() { return current < 0 ? &main_locks : static_cast<void*>(&tasks[current]); }
unsigned& locks() { return current < 0 ? main_locks : tasks[current].locks; }
void CALLBACK enter(void* p) {
  Task& task = *static_cast<Task*>(p); task.entry(task.argument);
  assert(!task.locks); task.done = true;
  SwitchToFiber(main_fiber); std::abort();
}
}
namespace host_sync {
int spawn(Entry entry, void* argument) {
  if (!main_fiber) { main_fiber = ConvertThreadToFiber(nullptr); assert(main_fiber); }
  assert(count < 16); int id = count++;
  tasks[id] = {nullptr, entry, argument, false, false, 0};
  tasks[id].fiber = CreateFiber(128*1024, enter, &tasks[id]); assert(tasks[id].fiber); return id;
}
void yield() { assert(current >= 0); SwitchToFiber(main_fiber); }
void run() {
  for (unsigned rounds = 0; rounds < 10000; ++rounds) {
    bool active = false;
    for (int i = 0; i < count; ++i) if (!tasks[i].done) {
      active = true; current = i; SwitchToFiber(tasks[i].fiber); current = -1;
    }
    if (!active) return;
  }
  assert(false && "cooperative deadlock");
}
void cancel(int id) { assert(id >= 0 && id < count); tasks[id].cancelled = true; }
bool finished(int id) { return tasks[id].done; }
unsigned blocked() { return waits; }
void reset() {
  assert(current == -1 && !main_locks);
  for (int i = 0; i < count; ++i) { assert(tasks[i].done && !tasks[i].locks); DeleteFiber(tasks[i].fiber); }
  count = 0; waits = 0;
}
}
namespace vfs::detail {
bool cancelled() { return current >= 0 && tasks[current].cancelled; }
bool WaitQueue::wait(u32 observed) {
  while (epoch_ == observed && !cancelled()) { ++waits; host_sync::yield(); }
  return !cancelled();
}
bool Mutex::owned() const { return owner_ == identity(); }
bool Mutex::lock(bool interruptible) {
  assert(!owned() && "recursive VFS mutex");
  if (interruptible && cancelled()) return false;
  if (!owner_) { owner_ = identity(); ++locks(); return true; }
  Waiter waiter{identity(), nullptr};
  if (tail_) tail_->next = &waiter; else head_ = &waiter;
  tail_ = &waiter;
  for (;;) {
    ++waits; host_sync::yield();
    if (owned()) {
      ++locks();
      if (interruptible && cancelled()) { unlock(); return false; }
      return true;
    }
    if (interruptible && cancelled()) {
      Waiter* previous = nullptr;
      for (Waiter* p = head_; p; previous = p, p = p->next) if (p == &waiter) {
        if (previous) previous->next = p->next; else head_ = p->next;
        if (tail_ == p) tail_ = previous;
        return false;
      }
      assert(false);
    }
  }
}
void Mutex::unlock() {
  assert(owned() && locks()); --locks();
  if (head_) {
    owner_ = head_->thread; head_ = head_->next;
    if (!head_) tail_ = nullptr;
  } else owner_ = nullptr;
}
}
