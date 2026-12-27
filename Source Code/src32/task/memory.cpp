#include "internal.h"
#include "../mm/page.h"
#include "../mm/vma.h"
#include "../sync/irq.h"
#include "../klog.h"
#include "../panic.h"

namespace task {
namespace {
IntrusiveQueue<Thread> waiting[2];
u32 nextDomain;
constexpr u32 RetryLimit = 4;
// A slice is now smaller than a table. Keep a finite guard without mistaking
// a valid dense/sparse scan of all indexed address spaces for exhaustion.
// TODO(8.7审查)：这个上限约 2×10^8 次服务访问，实际碰不到；请求能结束靠 RetryLimit 和候选穷尽。
// 要成为有效的有限保护，改为按连续无进展的服务轮数计。
constexpr u32 RecoveryWorkLimit = MaxProcesses *
  (2u * ((USER_END - USER_BASE) / PAGE_SIZE)) * 2u;

void releaseReservation(MemoryRequest& request) {
  if (request.data) {
    if (!page_free(request.data)) { panic("Memory reservation data ownership", request.data, request.pid); }
    request.data = 0;
  }
  if (request.table) {
    if (!kpage_free(request.table)) { panic("Memory reservation table ownership", request.pid, 0); }
    request.table = nullptr;
  }
}

bool park() {
  Thread& thread = *threads[currentThread];
  auto& request = thread.memory;
  const auto status = request.failure;
  if (status != UserPageStatus::DataNoMemory && status != UserPageStatus::TableNoMemory) { return false; }
  if (!request.active()) {
    ++thread.process->memoryWaiters;
    request.kind = MemoryKind::Page;
    request.pid = current->pid;
    request.space = &current->space;
    request.lifetime = current->space.identity;
  }
  releaseReservation(request);
  request.domain = status == UserPageStatus::TableNoMemory ? MemoryDomain::Low : MemoryDomain::Data;
  // Attempts belong to this page preparation; a new page starts a new request.
  request.failed = request.attempts >= RetryLimit;
  request.recovering = request.domain == MemoryDomain::Data && mm::page_watermark() == mm::PageWatermark::Critical;
  request.lowEpoch = mm::lowReleaseEpoch();
  request.highEpoch = mm::highReleaseEpoch();
  pr_debug("MEM request pid="); pr_debug_hex(request.pid);
  pr_debug(" domain="); pr_debug_hex(static_cast<u32>(request.domain));
  pr_debug(" page="); pr_debug_hex(request.page); pr_debug("\n");
  sync::IrqGuard guard;
  if (thread.waitOp != WaitReason::NONE) { observeMemoryWait(thread); }
  request.recheck = false;
  thread.state = ThreadState::BLOCKED;
  if (!waiting[static_cast<u32>(request.domain)].push(thread)) {
    panic("Memory request already queued", request.pid, thread.index);
  }
  return true;
}

void wake(Thread& thread, UserPageStatus failure = UserPageStatus::Ok) {
  if (failure != UserPageStatus::Ok) {
    const auto& r = thread.memory;
    pr_debug("MEM request finished pid="); pr_debug_hex(r.pid);
    pr_debug(" attempts="); pr_debug_hex(r.attempts);
    pr_debug(" work="); pr_debug_hex(r.work);
    pr_debug(failure == UserPageStatus::Invalid ? " reason=invalid\n" :
      r.attempts >= RetryLimit ? " reason=retry-limit\n" :
      r.work > RecoveryWorkLimit ? " reason=work-limit\n" : " reason=exhausted\n");
  }
  sync::IrqGuard guard;
  thread.memory.servicing = false;
  thread.memory.failed = failure != UserPageStatus::Ok;
  thread.memory.failure = failure;
  enqueueReady(thread);
}

void rotate(Thread& thread) {
  sync::IrqGuard guard;
  thread.memory.servicing = false;
  if (thread.memory.recheck) { enqueueReady(thread); return; }
  if (!waiting[static_cast<u32>(thread.memory.domain)].push(thread)) {
    panic("Memory queue ownership", thread.index, 0);
  }
}

bool validPage(const Thread& thread, u32* visits = nullptr, mm::PageResolution* result = nullptr) {
  const auto& r = thread.memory;
  const auto& p = *thread.process;
  if (p.pid != r.pid || &p.space != r.space || p.space.identity != r.lifetime || p.life != ProcessLife::Live) { return false; }
  const auto resolution = p.space.inspect(r.page, r.write, visits);
  if (result) { *result = resolution; }
  return resolution.region && (resolution.region->type == mm::VmaType::Anonymous ||
      resolution.region->type == mm::VmaType::Stack || resolution.region->type == mm::VmaType::Bss) &&
    (resolution.action == mm::PageAction::Ready || resolution.action == mm::PageAction::ZeroAnonymous ||
     resolution.action == mm::PageAction::ZeroStack || resolution.action == mm::PageAction::ZeroBss);
}

bool reserve(MemoryRequest& r) {
  const u32 cost = (!(r.space->pd[pde_index(r.page)] & PAGE_PRESENT) && !r.table ? 16 : 0) + (!r.data ? 16 : 0);
  if (!maintenanceBudget.available(cost)) { return false; }
  // Reserve the low-only resource first. A data page must never consume the
  // single remaining low page that this request needs for its page table.
  if (!(r.space->pd[pde_index(r.page)] & PAGE_PRESENT) && !r.table) {
    maintenanceBudget.take(mm::MaintenanceWork::Reserve);
    r.table = paging_user_reserve_table(r.space->pd);
    if (!r.table) { r.domain = MemoryDomain::Low; r.failure = UserPageStatus::TableNoMemory; return false; }
  }
  if (!r.data) { maintenanceBudget.take(mm::MaintenanceWork::Reserve); r.data = page_alloc(); }
  if (!r.data) { r.domain = MemoryDomain::Data; r.failure = UserPageStatus::DataNoMemory; return false; }
  return true;
}
}

void cancelMemory(Thread& thread) {
  sync::IrqGuard guard;
  forgetMemoryWait(thread);
  auto& r = thread.memory;
  if (thread.schedLink.owner == &waiting[0] || thread.schedLink.owner == &waiting[1]) {
    thread.schedLink.owner->erase(thread);
  }
  releaseReservation(r);
  if (r.active()) { --thread.process->memoryWaiters; }
  r = {};
}

void noteMemoryFailure(u32 page, bool write, UserPageStatus status) {
  if (!current || currentThread < 0 || status == UserPageStatus::Ok) { return; }
  auto& request = threads[currentThread]->memory;
  request.page = page;
  request.write = write;
  request.failure = status;
  switch (status) {
    case UserPageStatus::TableNoMemory: request.domain = MemoryDomain::Low; break;
    case UserPageStatus::AddressLimit: request.domain = MemoryDomain::Address; break;
    case UserPageStatus::QuotaLimit: request.domain = MemoryDomain::Quota; break;
    case UserPageStatus::MetadataNoMemory: request.domain = MemoryDomain::Metadata; break;
    case UserPageStatus::Admission: request.domain = MemoryDomain::Admission; break;
    default: request.domain = MemoryDomain::Data; break;
  }
}

UserPageStatus recoverUserPage(u32 page, bool write, UserPageStatus status) {
  Thread& thread = *threads[currentThread];
  cancelMemory(thread);
  while (status == UserPageStatus::DataNoMemory || status == UserPageStatus::TableNoMemory) {
    if (current->life != ProcessLife::Live) { return UserPageStatus::Invalid; }
    noteMemoryFailure(page, write, status);
    const bool observed = thread.waitOp != WaitReason::NONE;
    park();
    const auto wake = suspendCurrent();
    if (wake == SleepResult::Terminated || (observed && thread.waitOp == WaitReason::NONE)) {
      cancelMemory(thread); return UserPageStatus::Invalid;
    }
    if (awaitUserAccess() != S_OK) { cancelMemory(thread); return UserPageStatus::Invalid; }
    auto& r = thread.memory;
    if (r.recheck) { forgetMemoryWait(thread); return UserPageStatus::Ok; }
    if (r.failed) { status = r.failure; break; }
    status = resolveUserPage(*current, page, write);
  }
  cancelMemory(thread);
  return status;
}

void recheckMemoryWait(Thread& thread) {
  if (!thread.memory.active()) { panic("Invalid memory wait observer", thread.index, 0); }
  thread.memory.recheck = true;
  if (thread.state == ThreadState::BLOCKED && !thread.memory.servicing) {
    if (thread.schedLink.owner != &waiting[0] && thread.schedLink.owner != &waiting[1]) {
      panic("Memory wait scheduling ownership", thread.index, 0);
    }
    thread.schedLink.owner->erase(thread);
    enqueueReady(thread);
  }
}

bool memoryHasWork() { return (!waiting[0].empty() || !waiting[1].empty()) && !deviceExitPending(); }

void serviceMemory() {
  // Queue visits, validation and reservations borrow from the same allowance
  // as candidate scans and migration. Continuations remain inside the thread.
  const u32 firstDomain = nextDomain++ % 2;
  for (u32 count = 0; count < 2; ++count) {
    if (!maintenanceBudget.available(36)) { return; }
    maintenanceBudget.take(mm::MaintenanceWork::Owner);
    const u32 domain = (firstDomain + count) % 2;
    // IRQ observers record recheck while this request is owned by the service.
    Thread* thread;
    {
      sync::IrqGuard guard;
      thread = waiting[domain].pop();
      if (thread) { thread->memory.servicing = true; }
    }
    if (!thread) { continue; }
    if (accessClosed(*thread->process)) {
      rotate(*thread); continue;
    }
    maintenanceBudget.take(mm::MaintenanceWork::Pte);
    auto& r = thread->memory;
    u32 visits = 0;
    mm::PageResolution resolution{};
    const bool valid = validPage(*thread, &visits, &resolution);
    if (visits > 32 || !maintenanceBudget.take(mm::MaintenanceWork::Vma, visits)) { panic("Memory lookup budget", visits, r.pid); }
    if (!valid) { releaseReservation(r); wake(*thread, UserPageStatus::Invalid); continue; }
    if (resolution.action == mm::PageAction::Ready) { releaseReservation(r); wake(*thread); continue; }
    if (r.failed || ++r.work > RecoveryWorkLimit) {
      releaseReservation(r); wake(*thread, r.failure); continue;
    }
    // An actual release makes a previously failed reservation eligible again.
    if (r.lowEpoch != mm::lowReleaseEpoch() ||
        (r.domain == MemoryDomain::Data && r.highEpoch != mm::highReleaseEpoch())) { r.recovering = false; }
    if (!r.recovering && reserve(r)) { ++r.attempts; wake(*thread); continue; }
    r.lowEpoch = mm::lowReleaseEpoch(); r.highEpoch = mm::highReleaseEpoch();
    r.recovering = true;
    const auto progress = recoverMemoryResource(r.domain, thread->process);
    if (!maintenanceBudget.available(32)) {
      rotate(*thread);
      continue;
    }
    if (progress == ReclaimProgress::Exhausted) {
      // Recheck the allocator after candidate processing; exhaustion of victim
      // selection is not itself proof that the resource is still unavailable.
      if (reserve(r)) { ++r.attempts; wake(*thread); continue; }
      releaseReservation(r); wake(*thread, r.failure); continue;
    }
    if (progress == ReclaimProgress::Released) {
      r.recovering = false;
      // Claim the released resource before another user thread can spend it.
      if (reserve(r)) { ++r.attempts; wake(*thread); continue; }
    }
    rotate(*thread);
  }
}

}
