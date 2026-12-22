#include "kernel_stack.h"
#include "../api.h"
#include "../kernel.h"
#include "../lib/kstring.h"
#include "../klog.h"
#include "../panic.h"
#include "../x86.h"

namespace task {
namespace {
bool occupied[mm::KernelStackSlots];

u32 kernelEntry(const u32* pd, u32 address) {
  const u32 pde = pd[pde_index(address)];
  if (!(pde & PAGE_PRESENT) || (pde & PAGE_USER)) {
    panic("Kernel stack PDE invalid", address, pde);
  }
  return static_cast<const u32*>(phys_to_virt(entry_address(pde)))[pte_index(address)];
}
}

int KernelStack::allocate() {
  if (slot) { return S_INVALID; }
  u32 index = 0;
  while (index < mm::KernelStackSlots && occupied[index]) { ++index; }
  if (index == mm::KernelStackSlots) { return S_LIMIT; }
  occupied[index] = true;
  slot = index + 1;
  for (u32 i = 0; i < UsablePages; ++i) {
    pages[i] = page_alloc_kernel_stack();
    if (!pages[i]) {
      release();
      return S_NOMEM;
    }
    paging_kernel_stack_map(bottom() + i * PAGE_SIZE, pages[i]);
  }
  memset(reinterpret_cast<void*>(bottom()), 0, UsableBytes);
  return S_OK;
}

void KernelStack::release() {
  if (!slot) { return; }
  u32 esp;
  __asm__ volatile("mov %%esp,%0" : "=r"(esp));
  if (esp >= bottom() && esp < top()) { panic("Releasing active kernel stack", esp, slot); }
  for (u32 i = 0; i < UsablePages; ++i) {
    if (!pages[i]) { continue; }
    paging_kernel_stack_map(bottom() + i * PAGE_SIZE, PHYS_NULL);
    if (!page_free_kernel_stack(pages[i])) { panic("Kernel stack frame ownership", pages[i], slot); }
    pages[i] = PHYS_NULL;
  }
  occupied[slot - 1] = false;
  slot = 0;
}

u32 KernelStack::bottom() const {
  return slot ? mm::KernelStackBase + (slot - 1) * mm::KernelStackSlotBytes + PAGE_SIZE : 0;
}

u32 KernelStack::top() const {
  return slot ? bottom() + UsableBytes : 0;
}

u32 KernelStack::lowPageCount() const {
  u32 count = 0;
  for (phys_t page : pages) { count += page && page < direct_map_end; }
  return count;
}

void KernelStack::selfTest() {
  const u32 before = free_pages;
  const u32 lowBefore = mm::page_pool_low().free;
  const u32 highBefore = mm::page_pool_high().free;
  KernelStack stack{};
  u32* pd = paging_user_create();
  const u32* kernel = static_cast<const u32*>(phys_to_virt(page_floor(read_cr3())));
  if (!pd || stack.allocate() != S_OK || stack.allocate() != S_INVALID ||
      stack.top() - stack.bottom() != UsableBytes || free_pages + UsablePages + 1 != before ||
      mm::page_pool_low().free + stack.lowPageCount() + 1 != lowBefore ||
      mm::page_pool_high().free + UsablePages - stack.lowPageCount() != highBefore) {
    panic("Kernel stack allocation self-check", free_pages, before);
  }
  const u32 guard = stack.bottom() - PAGE_SIZE;
  if (kernelEntry(kernel, guard) || kernelEntry(pd, guard)) {
    panic("Kernel stack guard present", guard, stack.slot);
  }
  for (u32 i = 0; i < UsablePages; ++i) {
    const u32 address = stack.bottom() + i * PAGE_SIZE;
    const u32 entry = make_entry(stack.pages[i], PAGE_PRESENT | PAGE_WRITE);
    // Zeroing the stack lets the CPU set the accessed and dirty bits.
    constexpr u32 AccessedDirty = (1u << 5) | (1u << 6);
    if ((kernelEntry(kernel, address) & ~AccessedDirty) != entry ||
        (kernelEntry(pd, address) & ~AccessedDirty) != entry) {
      panic("Kernel stack shared mapping", address, i);
    }
  }

  const u32 faults = fault_count;
  __asm__ volatile(
      "movl $1f, %[resume]\n\t"
      "movl $14, %[expected]\n\t"
      "movl $0, (%[guard])\n\t"
      "1:"
      : [resume] "=m"(fault_resume), [expected] "=m"(fault_expected)
      : [guard] "r"(guard) : "memory");
  if (fault_count != faults + 1 || fault_resume || fault_expected) {
    panic("Kernel stack guard did not fault", guard, fault_count);
  }
  auto* bottom = reinterpret_cast<volatile u32*>(stack.bottom());
  auto* top = reinterpret_cast<volatile u32*>(stack.top() - sizeof(u32));
  *bottom = 0x13579bdf;
  *top = 0x2468ace0;
  if (*bottom != 0x13579bdf || *top != 0x2468ace0) { panic("Kernel stack boundaries", *bottom, *top); }
  const u32 address = stack.bottom();
  stack.release();
  stack.release();
  if (stack.top() || kernelEntry(pd, address) || kernelEntry(pd, address + PAGE_SIZE)) {
    panic("Kernel stack release mapping", address, stack.slot);
  }
  paging_user_destroy(pd);

  // Reserve the bitmap synthetically to verify slot exhaustion without consuming pages.
  for (bool& used : occupied) { used = true; }
  if (stack.allocate() != S_LIMIT || stack.top() || free_pages != before) {
    panic("Kernel stack slot exhaustion", free_pages, before);
  }
  for (bool& used : occupied) { used = false; }
  if (stack.allocate() != S_OK || stack.bottom() != address ||
      *bottom || *top) {
    panic("Kernel stack slot reuse", stack.bottom(), address);
  }
  stack.release();
  if (free_pages != before || mm::page_pool_low().free != lowBefore || mm::page_pool_high().free != highBefore) {
    panic("Kernel stack frame leak", free_pages, before);
  }
  pr_debug("TASK kernel stack area self-check passed (8 KiB usable + 4 KiB guard)\n");
}
}
