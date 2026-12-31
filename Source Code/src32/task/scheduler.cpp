#include "internal.h"
#include "../crash.h"
#include "../klog.h"
#include "../panic.h"
#include "../sync/irq.h"
#include "../lib/kstring.h"
#include "../mm/page.h"
#include "../mm/page_cache.h"
#include "../mm/vma.h"

extern "C" {
  task::ScheduleStats task_schedule_stats;
  u64 task_cycles_per_tick;
  u32 task_sleep_stats[16]; // Eight sites: suspensions, then terminated returns.
  mm::MaintenanceStats memory_maintenance_stats;
}


namespace task {
  void diagnosticStack(u32& bottom,u32& top) {
    bottom=0x70000;
    top=0x80000;
    if (current && currentThread>=0 && threads[currentThread]) {
      const auto& stack=threads[currentThread]->kernelStack;
      bottom=stack.bottom();
      top=stack.top();
    }
  }
  u64 scheduleEpoch = 1;
  static u32 lastBoost;
  u32 effectiveRank(const Thread& t) {
    if (t.process->schedulingClass == SchedulingClass::Kernel) { return 0; }
    if (t.process->schedulingClass == SchedulingClass::System) { return 1; }
    return 2 + (t.process->life == ProcessLife::Terminating || t.feedback.epoch != scheduleEpoch ? 0 : t.feedback.level);
  }
  void prepareSchedule(Thread& t) {
    t.feedback.refresh(scheduleEpoch, t.sliceRemaining, task_cycles_per_tick);
    if (t.process->life == ProcessLife::Terminating && t.feedback.level) {
      t.feedback.level=0;
      if(t.sliceRemaining > task_cycles_per_tick*2) { t.sliceRemaining=task_cycles_per_tick*2; }
    }
    if (!t.sliceRemaining) { t.sliceRemaining=task_cycles_per_tick * SliceTicks[effectiveRank(t)>=2 ? effectiveRank(t)-2 : 0]; }
  }
  void chargeSchedule(Thread& t, u64 used) {
    t.runCycles += used;
    if (t.feedback.charge(used, t.sliceRemaining,
        t.process->schedulingClass == SchedulingClass::User && t.process->life == ProcessLife::Live)) {
      ++task_schedule_stats.exhaustions;
    }
  }
  namespace {
  u32 schedulerContext;
  bool dispatchedUser;
  bool needReschedule;
  bool maintenancePending;
  u64 dispatchStarted;
  u64 previousDispatchCycles;
  u64 cycleClock() {
    u32 low, high;
    __asm__ volatile("xorl %%eax,%%eax; cpuid; rdtsc" : "=a"(low), "=d"(high) :: "ebx", "ecx", "memory");
    return (static_cast<u64>(high) << 32) | low;
  }
  static_assert(sizeof(Thread) <= 512, "Thread exceeds slab class");
  // Empty tags alone do not erase physical registers visible through FNSAVE.
  static const X87State cleanX87{0x027f, 0, 0xffff, 0, 0, 0, 0, {}};
  static constexpr u32 TaskSwitched = 1u << 3;
  static void resetX87() {
    __asm__ volatile("frstor %0" :: "m"(cleanX87) : "memory");
    write_cr0(read_cr0() | TaskSwitched);
  }

  void calibrateClock() {
    u32 before, changed;
    __asm__ volatile("pushfl; popl %0" : "=r"(before));
    u32 probe = before ^ (1u << 21);
    __asm__ volatile("pushl %1; popfl; pushfl; popl %0; pushl %2; popfl" : "=&r"(changed) : "r"(probe), "r"(before) : "memory", "cc");
    if (!((before ^ changed) & (1u << 21))) { panic("CPU requires CPUID/TSC", 0, 0); }
    u32 a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (!(d & (1u << 4))) { panic("CPU requires TSC", d, 0); }
    if (!(d & 1)) { panic("CPU requires x87", d, 0); }
    cli();
    // Clear EM/TS, set MP (WAIT observes TS) and NE (native #MF).
    write_cr0((read_cr0() & ~0x0cu) | 0x22u);
    __asm__ volatile("fninit");
    resetX87();
    u32 edge = ticks;
    do { idle_halt(); cli(); } while (ticks == edge);
    const u64 start = cycleClock(); edge = ticks;
    do { idle_halt(); cli(); } while (static_cast<u32>(ticks - edge) < 4);
    task_cycles_per_tick = (cycleClock() - start) >> 2;
    if (!task_cycles_per_tick) { panic("Invalid TSC calibration", 0, 0); }
    sti(); pr_debug("TASK calibrated execution clock ready\n");
  }

  UserFrame* entryFrame(Thread& t) {
    return reinterpret_cast<UserFrame*>(t.kernelStack.top() - sizeof(UserFrame));
  }

  [[noreturn]] void kernelEntry() {
    auto& t = *threads[currentThread];
    t.firstDispatch = false; dispatchedUser = true;
    sti(); t.kernelEntry();
    if (t.heldLocks) { panic("Kernel thread exits holding mutex", t.index, t.heldLocks); }
    cli(); t.inKernel = false; t.cancel();
    task_switch(&t.context, schedulerContext);
    panic("Finished kernel thread resumed", 0, 0);
    __builtin_unreachable();
  }

  void prepareContext(Thread& t) {
    auto* context = reinterpret_cast<u32*>(entryFrame(t)) - 5;
    context[0] = context[1] = context[2] = context[3] = 0;
    context[4] = reinterpret_cast<u32>(t.kernelEntry ? &kernelEntry : &task_thread_entry);
    t.context = reinterpret_cast<u32>(context);
  }
#ifdef PAVONIS_SHELL_BRIDGE
  [[gnu::noinline]] void overflowStackProbe(u32 depth) {
    volatile u8 frame[512];
    frame[0] = (u8)depth;
    // Keep the entire array live across recursion, even under scalar replacement.
    asm volatile("" : : "m"(frame) : "memory");
    if (depth) { overflowStackProbe(depth - 1); }
    asm volatile("" : : "m"(frame) : "memory");
    frame[511] = frame[0];
  }
#endif
  }

  u32 userAccessEpoch() { return current && currentThread >= 0 ? threads[currentThread]->sleepEpoch : 0; }

  int awaitUserAccess() {
    if (!current || currentThread < 0) { return S_INVALID; }
    auto& t = *threads[currentThread];
    while (current->life == ProcessLife::Live && accessClosed(*current)) {
      if (t.heldLocks) { return S_AGAIN; }
      parkAccess(t);
      suspendCurrent();
    }
    return current->life == ProcessLife::Live ? S_OK : S_CLOSED;
  }

  SleepResult suspendCurrent(SleepClass kind) {
    const auto flags = sync::saveAndDisable();
    Thread& t = *threads[currentThread];
    const u32 site = t.memory.active() ? 5 : accessClosed(*current) ? 6 :
      t.waitOp == WaitReason::PIPE_READ || t.waitOp == WaitReason::PIPE_WRITE ? 1 :
      t.waitOp == WaitReason::COMPLETION ? 2 : t.waitOp == WaitReason::JOIN ? 4 :
      t.waitOp == WaitReason::EVENT ? 7 : t.waitOp != WaitReason::NONE ? 3 : 0;
    const bool objectWait = t.waitOp != WaitReason::NONE;
    t.sleepClass = kind;
    if (current->life == ProcessLife::Live || kind == SleepClass::Uninterruptible) {
      if (!consumeWake(t)) {
        ++task_sleep_stats[site];
        ++t.sleepEpoch;
        task_switch(&t.context, schedulerContext);
      }
    }
    if (current->life != ProcessLife::Live) { ++task_sleep_stats[8 + site]; }
    t.sleepClass = SleepClass::Interruptible;
    sync::restore(flags);
    return current->life != ProcessLife::Live ? SleepResult::Terminated :
      objectWait && t.waitResult == S_TIMEOUT ? SleepResult::Timeout :
      objectWait && (t.waitResult == S_BADHANDLE || t.waitResult == S_CLOSED) ? SleepResult::Closed : SleepResult::Woken;
  }

  bool cooperate() {
    if (current->life != ProcessLife::Live) { return false; }
    const auto& thread = *threads[currentThread];
    if (needReschedule || schedulerPreempt() || cycleClock() - dispatchStarted >= thread.sliceRemaining) {
      return suspendCurrent() != SleepResult::Terminated;
    }
    return true;
  }

  // Called after the interrupt handler has finished, including the PIC EOI.
  extern "C" void task_irq_tail() {
    Thread& t = *threads[currentThread];
    if (current->life == ProcessLife::Live && accessClosed(*current)) {
      t.inKernel = true;
      if (awaitUserAccess() == S_AGAIN) { panic("User return holding a lock", t.index, t.heldLocks); }
      t.inKernel = false;
    }
    if (current->life != ProcessLife::Live) { t.switchRequested = true; }
    if (current->jobStopped || needReschedule || schedulerPreempt()) { t.switchRequested = true; }
    if (!t.switchRequested) { return; }
    t.inKernel = false;
    t.firstDispatch = false;
    if (current->life == ProcessLife::Terminating) { t.cancel(); }
    task_switch(&t.context, schedulerContext);
  }

  // First dispatch only. Suspended activations return through task_switch.
  extern "C" UserFrame* task_first_entry() {
    Thread& t = *threads[currentThread];
    if (current->life != ProcessLife::Live) {
      t.cancel(); task_switch(&t.context, schedulerContext);
      panic("Terminated first entry resumed", current->pid, t.index);
    }
#ifdef PAVONIS_SHELL_BRIDGE
    if (t.overflowProbe) {
      pr_debug("TASK kernel stack overflow probe armed\n");
      overflowStackProbe(KernelStack::UsableBytes / 512 + 1);
      panic("Kernel stack overflow probe returned", t.index, t.tid);
    }
#endif
    if (accessClosed(*current)) { panic("Closed address space at user entry", current->pid, t.index); }
    t.firstDispatch = false;
    dispatchedUser = true;
    return entryFrame(t);
  }
  mm::MaintenanceBudget maintenanceBudget;
  bool maintenanceCommitted;
  namespace {
    phys_t kernelDirectory;
    mm::PageWatermark observedWatermark, observedLowWatermark, observedHighWatermark;
    bool reclaimPending;
    bool lowReclaimPending, highReclaimPending;
    bool victimPending[2], noVictimReported;
    u32 maintenanceLane;
    enum class MigrationState : u8 { Idle, Scanning, Exhausted, DestinationFailed };
    MigrationState migrationState;
    struct MigrationCursor { u32 pid, page; };
    MigrationCursor migrationCursor;
    u32 migrationFailedAt;
    u32 migrationRemaining, migrationEpoch;

    void requireUnbound(bool interrupts) {
      if (current || currentThread != -1 || read_cr3() != kernelDirectory ||
          !!(sync::readState() & sync::InterruptEnabled) != interrupts) {
        panic("Scheduler context/CR3/IF contract", read_cr3(), (u32)currentThread);
      }
    }

    bool observePoolWatermark(const char* pool, mm::PagePoolStats stats, mm::PageWatermark& observed) {
      if (stats.watermark == observed) { return false; }
      pr_debug("MEM watermark ");
      pr_debug(pool);
      pr_debug(" from=");
      pr_debug_hex((u32)observed);
      pr_debug(" to=");
      pr_debug_hex((u32)stats.watermark);
      pr_debug(" free=");
      pr_debug_hex(stats.free);
      pr_debug("\n");
      observed = stats.watermark;
      return true;
    }

    void observeWatermark() {
      using mm::cache::Pressure;
      const auto watermark = mm::page_watermark();
      if (watermark != observedWatermark) {
        pr_debug("MEM watermark from=");
        pr_debug_hex((u32)observedWatermark);
        pr_debug(" to=");
        pr_debug_hex((u32)watermark);
        pr_debug(" free=");
        pr_debug_hex(free_pages);
        pr_debug("\n");
        observedWatermark = watermark;
        reclaimPending = watermark != mm::PageWatermark::Normal;
        if (watermark != mm::PageWatermark::Critical) { noVictimReported = false; }
      }
      if (observePoolWatermark("low", mm::page_pool_low(), observedLowWatermark)) {
        lowReclaimPending = observedLowWatermark != mm::PageWatermark::Normal;
      }
      if (observePoolWatermark("high", mm::page_pool_high(), observedHighWatermark)) {
        highReclaimPending = observedHighWatermark != mm::PageWatermark::Normal;
      }
      // A reader can drop its last pin without a watermark transition.
      if (watermark != mm::PageWatermark::Normal && mm::cache::reclaimable(Pressure::Global)) {
        reclaimPending = true;
      }
      if (observedLowWatermark != mm::PageWatermark::Normal && mm::cache::reclaimable(Pressure::Low)) {
        lowReclaimPending = true;
      }
      if (observedHighWatermark != mm::PageWatermark::Normal && mm::cache::reclaimable(Pressure::High)) {
        highReclaimPending = true;
      }
    }

    bool migrationAllowed(bool requested = false) {
      return (requested || mm::page_watermark_low() == mm::PageWatermark::Critical) && mm::migrationHasHeadroom();
    }

    void migrateLowPages(bool requested = false) {
      using Work = mm::MaintenanceWork;
      if (!migrationAllowed(requested)) { migrationState = MigrationState::Idle; return; }
      if (migrationState == MigrationState::Idle ||
          (migrationState == MigrationState::Exhausted && migrationEpoch != lowReclaimEpoch()) ||
          (migrationState == MigrationState::DestinationFailed && migrationFailedAt != mm::highReleaseEpoch())) {
        migrationState = MigrationState::Scanning; migrationRemaining = lowReclaimCount();
        migrationEpoch = lowReclaimEpoch(); migrationCursor = {};
      }
      if (migrationState != MigrationState::Scanning) { return; }
      if (!lowReclaimCount()) { migrationRemaining = 0; }
      if (migrationRemaining > lowReclaimCount()) { migrationRemaining = lowReclaimCount(); }
      while (migrationRemaining && maintenanceBudget.available(36)) {
        Process* p = lowReclaimFirst();
        if (!p) { return; }
        if (accessClosed(*p)) { rotateLowReclaim(*p); --migrationRemaining; migrationCursor = {}; continue; }
        auto& cursor = migrationCursor;
        if (cursor.pid != p->pid) { cursor.pid = p->pid; cursor.page = p->space.layout.begin / PAGE_SIZE; }
        u32 visits = 0;
        auto* vma = mm::vma_at_or_after(p->space.vma_root, cursor.page, &visits);
        if (visits > 32 || !maintenanceBudget.take(Work::Vma, visits)) { panic("Migration lookup budget", visits, p->pid); }
        if (!vma) {
          rotateLowReclaim(*p); --migrationRemaining; cursor = {}; continue;
        }
        const u32 end = vma->startPage + vma->pageCount;
        if (vma->type != mm::VmaType::Anonymous || !vma->resident) { cursor.page = end; continue; }
        if (cursor.page < vma->startPage) { cursor.page = vma->startPage; }
        const u32 va = cursor.page * PAGE_SIZE;
        maintenanceBudget.take(Work::Table);
        if (!paging_user_table_info(p->space.pd, va).low) {
          const u32 next = (pde_index(va) + 1) * (TABLE_BYTES / PAGE_SIZE);
          cursor.page = next < end ? next : end; continue;
        }
        maintenanceBudget.take(Work::Pte);
        const u32 entry = paging_user_entry(p->space.pd, va);
        if ((entry & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER) || entry_address(entry) >= direct_map_end) { ++cursor.page; continue; }
        if (!maintenanceBudget.available(34)) { return; }
        maintenanceBudget.take(Work::Reserve);
        const auto result = paging_user_migrate_low(p->space.pd, va);
        if (result == UserMigrationResult::NoDestination) {
          migrationFailedAt = mm::highReleaseEpoch(); migrationState = MigrationState::DestinationFailed; return;
        }
        ++cursor.page;
        if (result == UserMigrationResult::RolledBack) {
          maintenanceBudget.take(Work::Copy); maintenanceBudget.take(Work::Rollback);
        }
        if (result == UserMigrationResult::Moved) {
          maintenanceBudget.take(Work::Copy);
          maintenanceBudget.take(Work::Index, 2);
          if (!p->space.lowUserPages || !p->space.lowAnonPages) { panic("Migrated low anonymous count", p->pid, va); }
          --p->space.lowUserPages; --p->space.lowAnonPages; refreshLowReclaim(*p); refreshReclaim(*p, *vma);
          ++memory_maintenance_stats.releasedLow;
          if (!p->space.lowAnonPages) { --migrationRemaining; cursor = {}; }
          if (!migrationAllowed(requested)) { migrationState = MigrationState::Idle; break; }
        }
      }
      if (!migrationRemaining) { migrationState = MigrationState::Exhausted; }
    }

    bool endLowest(ReclaimScope scope, mm::PageWatermark level) {
      const bool critical = level == mm::PageWatermark::Critical;
      const auto progress = critical ? reclaimLowest(scope) : ReclaimProgress::Exhausted;
      // Exhaustion must allow HLT. The next interrupt rechecks the current
      // candidates, even when the watermark has not changed.
      victimPending[(u32)scope] = progress == ReclaimProgress::ScanPending && !deviceExitPending();
      return critical && progress == ReclaimProgress::Exhausted;
    }

    void reportGlobalExhaustion() {
      const bool critical = mm::page_watermark() == mm::PageWatermark::Critical;
      if (critical && noVictimReported) { return; }
      pr_debug("MEM reclaim no eligible process\n");
      if (critical) { noVictimReported = true; }
    }

    void reclaimGlobal() {
      victimPending[(u32)ReclaimScope::Global] = false;
      if (reclaimPending) {
        if (mm::cache::reclaim(mm::cache::Pressure::Global, maintenanceBudget) != mm::cache::Progress::Empty) { return; }
        reclaimPending = purgeOneRegion(ReclaimScope::Global) != ReclaimProgress::Exhausted;
        if (reclaimPending) { return; }
      }
      if (endLowest(ReclaimScope::Global, mm::page_watermark())) { reportGlobalExhaustion(); }
    }

    void reclaimLow() {
      victimPending[(u32)ReclaimScope::Low] = false;
      if (!lowReclaimPending && mm::page_watermark_low() != mm::PageWatermark::Critical) { return; }
      ++memory_maintenance_stats.lowTurns;
      if (lowReclaimPending) {
        if (mm::cache::reclaim(mm::cache::Pressure::Low, maintenanceBudget) != mm::cache::Progress::Empty) { return; }
        lowReclaimPending = purgeOneRegion(ReclaimScope::Low) != ReclaimProgress::Exhausted;
        if (lowReclaimPending) { return; }
      }
      migrateLowPages();
      if (migrationState != MigrationState::Scanning) { endLowest(ReclaimScope::Low, mm::page_watermark_low()); }
    }

    void containFault(const Frame& f,u32 address) {
      Thread& t=*threads[currentThread];
      const u32 top=t.stackTop;
      const u32 bottom=top-(t.stackBytes?t.stackBytes:UserStackBytes);
      const bool guard=f.vector==14 && address>=bottom-UserStackGuardBytes && address<bottom;
      if (guard) current->completionDetail=PROCESS_DETAIL_STACK;
      current->faultEip=f.eip;
      crash::Trace trace;
      trace.collect(f,bottom,top,USER_BASE,current->codeEnd,[](u32 va) {
        constexpr u32 mask=PAGE_PRESENT|PAGE_USER;
        return (paging_user_flags(current->space.pd,va)&mask)==mask;
      });
      KLOG_ERROR("task","user-fault","pid",current->pid);
      crash::field("USER crash pid=",current->pid);
      crash::field(" tid=",t.tid);
      pr_debug(" program="); pr_debug(current->name);
      pr_debug(" kind="); pr_debug(guard?"stack exhausted":crash::kind(f.vector));
      crash::registers(f,reinterpret_cast<const UserFrame&>(f).useresp,address);
      trace.print();
      current->retire(PROCESS_FAULTED, -(int)f.vector, f.vector);
    }

    void logPageOom(UserPageStatus status, u32 address) {
      if (status != UserPageStatus::DataNoMemory && status != UserPageStatus::TableNoMemory) { return; }
      const auto* node = mm::vma_find(current->space.vma_root, address / PAGE_SIZE);
      pr_debug(node && node->type == mm::VmaType::Bss ? "USER BSS " :
               node && node->type == mm::VmaType::Stack ? "USER stack " : "USER anonymous ");
      pr_debug(status == UserPageStatus::TableNoMemory ? "page table OOM address=" : "data page OOM address=");
      pr_debug_hex(address);
      pr_debug("\n");
    }

  }

  ReclaimProgress recoverMemoryResource(MemoryDomain domain, Process* requester) {

    const bool low = domain == MemoryDomain::Low ||
      (!mm::page_pool_high().free && mm::page_watermark_low() == mm::PageWatermark::Critical);
    const auto scope = low ? ReclaimScope::Low : ReclaimScope::Global;
    // A data fault can use a released high frame even when the low fallback
    // was critical. A missing page table specifically needs low memory.
    const auto target = domain == MemoryDomain::Low ? mm::cache::Pressure::Low : mm::cache::Pressure::Global;
    const auto cache = mm::cache::reclaim(target, maintenanceBudget);
    if (cache == mm::cache::Progress::Released) { return ReclaimProgress::Released; }
    if (cache == mm::cache::Progress::Pending) { return ReclaimProgress::ScanPending; }
    const auto purge = purgeOneRegion(scope);
    if (purge != ReclaimProgress::Exhausted) { return purge; }
    if (low) {
      const u32 epoch = mm::lowReleaseEpoch();
      migrateLowPages(true);
      if (mm::lowReleaseEpoch() != epoch) { return ReclaimProgress::Released; }
      if (migrationState == MigrationState::Scanning) { return ReclaimProgress::ScanPending; }
    }
    const auto result = reclaimLowest(scope, requester);
    if (!low && result == ReclaimProgress::Exhausted) { reportGlobalExhaustion(); }
    return result;
  }

  void requestPurge() {
    if (mm::page_watermark() != mm::PageWatermark::Normal) { reclaimPending = true; }
    if (mm::page_watermark_low() != mm::PageWatermark::Normal) { lowReclaimPending = true; }
    if (mm::page_watermark_high() != mm::PageWatermark::Normal) { highReclaimPending = true; }
  }
  bool hasWork(u32 now) {
    return mm::cache::cleanup_pending() || reclaimPending || lowReclaimPending || highReclaimPending ||
           victimPending[0] || victimPending[1] ||
           migrationState == MigrationState::Scanning || memoryHasWork() || transactionWork() || object_cleanup_work() || queuedWork(now);
  }

  void initScheduler() {
    kernelDirectory = read_cr3();
    Process& p = processes[0];
    Thread t{};
    const u32 now = ticks;
    if (hasWork(now)) { panic("Scheduler initial work", 0, 0); }
    p.life = ProcessLife::Live;
    t.process = &p;
    t.state = ThreadState::RUNNING;
    t.sleep(32);
    if (hasWork(now) || !hasWork(now + 32)) {
      panic("Scheduler sleep deadline", 0, 0);
    }
    expireTimers(now + 32);
    if (takeReady() != &t || t.state != ThreadState::RUNNING) {
      panic("Scheduler sleep wake", 0, 0);
    }
    t.cancel();
    armTimer(p.timer, now + 64, TimerKind::Run, &p);
    expireTimers(now + 64);
    if (takeReap() != &p || p.life != ProcessLife::Cleaning || hasWork(now + 64)) {
      panic("Scheduler run/reap queue", 0, 0);
    }
    memset((void*)&p, 0, sizeof(p));
    waitSelfTest();
    pr_debug("TASK scheduler state self-check passed\n");
  }

  void continued() {
    requireUnbound(false);
    task_schedule_stats.continued++;
  }

  void beforeIdle() {
    requireUnbound(false);
    // 在实际 HLT 边界独立记录违规，避免只观察宿主耗时来验证空闲策略。
    if (hasWork(ticks)) {
      task_schedule_stats.idleWithWork++;
      panic("Scheduler idle with work", ticks, task_schedule_stats.idleWithWork);
    }
    task_schedule_stats.idleHalts++;
  }
  // Ring 3 can be preempted; kernel code switches only at explicit waits.
  // Disk completion and lock handoff resume with the remaining slice.
  int interrupt(Frame* f) {
    if ((f->cs & 3) != 3) {
      return 0;
    }
    if (!current) {
      panic("Orphan user frame", f->eip, 0);
    }
    if (f->vector < 32) {
      if (f->vector == 7 && (read_cr0() & TaskSwitched)) {
        threads[currentThread]->usedX87 = true;
        __asm__ volatile("clts" ::: "memory");
        return 1; // Retry the instruction with the already sanitized registers.
      }
      const u32 faultAddress = f->vector == 14 ? read_cr2() : 0;
      // User faults retire a dynamic thread list. Let each cancellation use its
      // own short IRQ guard; kernel execution is still nonpreemptible.
      sti();
      if (f->vector == 14 && (f->error & ~3u) == 4u) {
        u32 address = faultAddress;
        const u32 page = page_floor(address);
        const auto status = resolveUserPage(*current, page, (f->error & 2u) != 0, true);
        if (status == UserPageStatus::Ok) {
          return 1;
        }
        logPageOom(status, address);
        Thread& thread = *threads[currentThread];
        thread.inKernel = true;
        const auto recovered = recoverUserPage(page, (f->error & 2u) != 0, status);
        thread.inKernel = false;
        if (recovered == UserPageStatus::DataNoMemory || recovered == UserPageStatus::TableNoMemory) {
          current->completionDetail = PROCESS_DETAIL_OOM;
        }
        if (recovered == UserPageStatus::Ok && current->life == ProcessLife::Live) { return 1; }
      }
      // A process ended while its fault slept for memory is not a user fault.
      if (current->life == ProcessLife::Live) { containFault(*f,faultAddress); }
      leave();
      return 1;
    }
    if (f->vector == 0x80) {
      Thread& t = *threads[currentThread];
      t.inKernel = true;
      t.deferMemory = false;
      sti();
      cancelMemory(t);
      const u32 result = dispatchSyscall(f);
      if (t.heldLocks) { panic("Syscall returns holding mutex", current->pid, t.heldLocks); }
      cancelMemory(t);
      if (current->life != ProcessLife::Live && !t.switchRequested) { leave(); }
      f->eax = result;
      t.inKernel = false;
      return 1;
    }
    return 0;
  }
  void schedulerBoost(u32 now) {
    const u32 elapsed = now - lastBoost;
    if (elapsed < BoostTicks) { return; }
    if (current && currentThread >= 0) {
      const u64 clock=cycleClock(); chargeSchedule(*threads[currentThread],clock-dispatchStarted); dispatchStarted=clock;
    }
    scheduleEpoch += elapsed / BoostTicks; lastBoost += (elapsed / BoostTicks) * BoostTicks;
    ++task_schedule_stats.boosts;
    if (current && currentThread>=0) { prepareSchedule(*threads[currentThread]); }
  }
  void tick(Frame* frame) {
    schedulerBoost(ticks);
    if (current && currentThread >= 0 && current != &kernelProcess) {
      if ((frame->cs & 3) == 3) { ++current->userSamples; } else { ++current->kernelSamples; }
    }
    if (!current) { return; }
    if (!timersDue(ticks) && !maintenancePending && cycleClock() - dispatchStarted < threads[currentThread]->sliceRemaining) { return; }
    needReschedule = true;
    if ((frame->cs & 3) == 3) { leave(); }
  }
  // 多级就绪队列；候选预算取本轮队列快照，重试失败后不会在本轮无限重访。
  StepResult step() {
    requireUnbound(true);
    if (!task_cycles_per_tick) { calibrateClock(); }
    task_schedule_stats.passes++;
    const u64 maximumCleanup = task_cycles_per_tick / 2;
    const u64 cleanupCycles = readyCount() && previousDispatchCycles < maximumCleanup
      ? previousDispatchCycles : maximumCleanup;
    const u64 cleanupDeadline = cycleClock() + cleanupCycles;
    maintenanceBudget.begin(memory_maintenance_stats);
    maintenanceBudget.turn();
    reapAndExpireRuns();
    maintenanceCommitted = false;
    observeWatermark();
    constexpr u32 lanes = 9;
    const u32 firstLane = maintenanceLane++ % lanes;
    for (u32 count = 0; count < lanes; ++count) {
      maintenanceBudget.turn();
      switch ((firstLane + count) % lanes) {
        case 8: mm::cache::cleanup_step(maintenanceBudget); break;
        case 0: if (!urgentReady()) { serviceCleanup(); } break;
        case 1:
          object_cleanup_step(maintenanceBudget);
          break;
        case 2: serviceTransactions(); break;
        case 3: serviceMemory(); break;
        case 4: if (!lowReclaimPending) { migrateLowPages(); } break;
        case 5: reclaimLow(); break;
        case 6:
          if (reclaimPending || mm::page_watermark() == mm::PageWatermark::Critical) { ++memory_maintenance_stats.globalTurns; }
          reclaimGlobal();
          break;
        case 7:
          if (highReclaimPending) {
            const u32 before = maintenanceBudget.used;
            const bool lowActive = lowReclaimPending || migrationState == MigrationState::Scanning;
            ++memory_maintenance_stats.highTurns;
            if (mm::cache::reclaim(mm::cache::Pressure::High, maintenanceBudget) == mm::cache::Progress::Empty) {
              highReclaimPending = purgeOneRegion(ReclaimScope::High) != ReclaimProgress::Exhausted;
            }
            if (lowActive && maintenanceBudget.used != before) { ++memory_maintenance_stats.highWhileLow; }
          }
          break;
      }
      observeWatermark();
    }
    observeWatermark();
    maintenanceBudget.finish();
    // Repeat batches for at most the preceding dispatch runtime (capped at 5 ms).
    // With no runnable threads, use the full window.
    // Never hold a batch across a thread switch; newly ready service/device work wins.
    while (!urgentReady() && cycleClock() < cleanupDeadline && (cleanupWork() || object_cleanup_work())) {
      maintenanceBudget.begin(memory_maintenance_stats);
      maintenanceBudget.turn(); serviceCleanup();
      maintenanceBudget.turn(); object_cleanup_step(maintenanceBudget);
      maintenanceBudget.finish();
      if (!maintenanceBudget.used) { break; }
    }
    maintenancePending = cleanupWork() || memoryHasWork() || transactionWork() || object_cleanup_work();
    const u32 budget = readyCount();
    StepResult result = StepResult::NoDispatch;
    u32 attempts = 0;
    while (attempts < budget) {
      cli();
      Thread* t = takeReady();
      if (!t) { sti(); break; }
      attempts++;
      Process* p = t->process;
      if (p->life != ProcessLife::Live && p->life != ProcessLife::Terminating) { panic("Retired process in ready queue", p->pid, 0); }
      if (p->life == ProcessLife::Live && p->jobStopped && !t->inKernel) { parkJob(*t); sti(); continue; }
      if (p->life == ProcessLife::Live && accessClosed(*p) && !t->inKernel) { parkAccess(*t); sti(); continue; }
      current = p;
      currentThread = (int)t->index;
      t->switchRequested = false;
      if (p == &kernelProcess) { paging_activate_kernel(); } else { paging_activate(p->space.pd); }
      setEntryStack(t->kernelStack.top());
      if (t->firstDispatch) { prepareContext(*t); }
      dispatchedUser = !t->firstDispatch;
      needReschedule = false;
      prepareSchedule(*t);
      const u64 sliceStarted = cycleClock();
      dispatchStarted = sliceStarted;
      if (t->usedX87) {
        __asm__ volatile("clts; frstor %0" :: "m"(t->x87) : "memory");
      }
      task_switch(&schedulerContext, t->context);
      if (t->usedX87) {
        // Never FWAIT here. A pending user exception belongs to that thread.
        __asm__ volatile("fnsave %0" : "=m"(t->x87) :: "memory");
        resetX87();
      }
      const u64 finished = cycleClock();
      previousDispatchCycles = finished - sliceStarted;
      const u64 used = finished - dispatchStarted;
      chargeSchedule(*t, used);
      if (dispatchedUser) {
        if (p != &kernelProcess) { process_switches++; }
        task_schedule_stats.dispatches++;
        result = StepResult::Ran;
      }
      paging_activate_kernel();
      setEntryStack(0);
      current = nullptr;
      currentThread = -1;
      finishTermination(*p);
      if (p->life == ProcessLife::Live) {
        if (t->state == ThreadState::EXITED) { releaseThreadStack(*t); }
        if (t->state == ThreadState::RUNNING) { enqueueReady(*t); }
        if (t->state == ThreadState::UNUSED) { releaseThread(*t); }
      }
      requireUnbound(false);
      task_schedule_stats.cleanups++;
      sti();
      if (dispatchedUser) { break; }
    }
    task_schedule_stats.candidates += attempts;
    if (attempts > task_schedule_stats.maxCandidates) {
      task_schedule_stats.maxCandidates = attempts;
    }
    if (result == StepResult::NoDispatch) { task_schedule_stats.noDispatch++; }
    requireUnbound(true);
    return result;
  }
}
