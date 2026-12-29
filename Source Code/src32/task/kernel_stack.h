#ifndef PAVONIS_TASK_KERNEL_STACK_H
#define PAVONIS_TASK_KERNEL_STACK_H
#include "../mm/paging.h"

namespace task {
// A live stack is released by the scheduler after switching off it.
class KernelStack {
public:
  static constexpr u32 UsableBytes = 8u * 1024u;
  static constexpr u32 GuardPages = 1u;
  static constexpr u32 UsablePages = UsableBytes / PAGE_SIZE;
  static constexpr u32 TotalPages = GuardPages + UsablePages;

  KernelStack() = default;
  KernelStack(const KernelStack&) = delete;
  KernelStack& operator=(const KernelStack&) = delete;

  int allocate();
  void release();
  u32 bottom() const;
  u32 top() const;
  u32 pageCount() const { return slot ? UsablePages : 0; }
  u32 lowPageCount() const;
  u32 slotNumber() const { return slot; }
  static void selfTest();

private:
  u32 slot;
  phys_t pages[UsablePages];
};
static_assert(KernelStack::UsableBytes % PAGE_SIZE == 0, "whole usable stack pages");
static_assert(KernelStack::TotalPages * PAGE_SIZE == mm::KernelStackSlotBytes, "stack slot layout");
static_assert(__is_trivially_copyable(KernelStack), "zero state needs no runtime construction");
}
#endif
