#include "../klog.h"
#include "../serial_log.h"
/* Preemption only at user boundaries. Kernel remains non-preemptible. */
#include "internal.h"
#include "../identifiers.h"
#include "../mm/kmalloc.h"
#include "../mm/paging.h"
#include "../mm/kmap.h"
#include "../mm/uaccess.h"
#include "../mm/vma.h"
#include "../mm/range.h"
#include "../object.h"
#include "../vfs/reclaim.h"
#include "../rtc.h"
#include "../pit.h"
#include "../filesys.h"
#include "../pipe.h"
#include "../terminal.h"
#include "../console.h"
#include "../console_region.h"
#include "../lib/kstring.h"
#include "../mm/page.h"
#include "../mm/page_cache.h"
#include "../mm/test_fault.h"
#include "../panic.h"
#include "../sync/irq.h"
#include "executable.h"
#include "xqtb.h"

namespace task {
#ifdef PAVONIS_SHELL_BRIDGE
  // A single private-VM rendezvous; only exact immutable probe/mode pairs arm it.
  static bool readyMarker(const char* expected, const char* actual, u32 length) {
    if (!expected || length != strlen(expected)) { return false; }
    for (u32 i=0; i<length; ++i) { if (expected[i]!=actual[i]) { return false; } }
    return true;
  }
  static WaitQueue testReadyQueue;
  static Process* testReadyOwner;
  static bool testReadyReleased;
  bool testContinueReady() {
    if(!testReadyOwner || testReadyReleased) { return false; }
    testReadyReleased=true; testReadyQueue.notifyAll(); return true;
  }
#endif

  ObjectCleanup* objectCleanupOwner() { return inThread() ? &current->cleanup.objects : nullptr; }
  // Indexed by byte offset. No user addresses survive the copy.
  struct StartupSnapshot {
    u8* pages[STARTUP_MAX / PAGE_SIZE];
    StartupInfo info;
    u32& word(u32 index) {
      return reinterpret_cast<u32*>(pages[index / 1024])[index % 1024];
    }
    u8 byte(u32 offset) const { return pages[offset / PAGE_SIZE][offset % PAGE_SIZE]; }
    void copy(u32 offset, u32 source, u32 bytes) {
      while (bytes) {
        u32 chunk = PAGE_SIZE - offset % PAGE_SIZE;
        if (chunk > bytes) chunk = bytes;
        memcpy(pages[offset / PAGE_SIZE] + offset % PAGE_SIZE, (const void*)source, chunk);
        source += chunk; offset += chunk; bytes -= chunk;
      }
    }
    bool valid(u32 table, u32 count, u32 base, u32 bytes, bool environment) {
      u32 pos = 0;
      for (u32 i = 0; i < count; ++i) {
        if (word(table + i) != pos) return false;
        bool separator = false;
        while (pos < bytes && byte(base + pos)) {
          if (byte(base + pos) == '=' && pos != word(table + i)) separator = true;
          ++pos;
        }
        if (pos == bytes || (environment && (!separator || byte(base + word(table + i)) == '='))) return false;
        ++pos;
      }
      return pos == bytes;
    }
    void release() {
      for (auto& page : pages) if (page) { kpage_free(page); page = nullptr; }
    }
  };
  static int vectorSize(const ProcessCreateSpec& s) {
    if (!(s.startup_flags & STARTUP_VECTOR))
      return s.envc || s.env_bytes || s.env_offsets || s.argc > RUN_ARGC || s.argv_bytes > RUN_ARGS ? S_INVALID : S_OK;
    if (s.size < sizeof(s)) return S_INVALID;
    if (4 * (u64(s.argc) + s.envc + 2) + s.argv_bytes + s.env_bytes > STARTUP_MAX) return S_LIMIT;
    if ((!s.argc != !s.argv_bytes) || (!s.argc != !s.offsets) ||
        (!s.envc != !s.env_bytes) || (!s.envc != !s.env_offsets) ||
        ((!s.argc && !s.envc) != !s.argv)) return S_INVALID;
    return S_OK;
  }
  static int snapshot(StartupSnapshot& v, CliInfo& cli, const ProcessCreateSpec& s) {
    const u32 env = s.argc + 1, strings = 4 * (env + s.envc + 1);
    const u32 total = strings + s.argv_bytes + s.env_bytes;
    v.info = {sizeof(StartupInfo), 1, s.argc, s.envc, 0, 0, 0, 0, 0, total};
    for (u32 offset = 0; offset < total; offset += PAGE_SIZE) {
      auto& page = v.pages[offset / PAGE_SIZE];
      page = static_cast<u8*>(kpage_alloc()); // zeroed, including sentinels and padding
      if (!page) return S_NOMEM;
    }
    v.copy(0, s.offsets, s.argc * 4);
    v.copy(env * 4, s.env_offsets, s.envc * 4);
    v.copy(strings, s.argv, s.argv_bytes + s.env_bytes);
    if (!v.valid(0, s.argc, strings, s.argv_bytes, false) ||
        !v.valid(env, s.envc, strings + s.argv_bytes, s.env_bytes, true)) return S_INVALID;
    cli.argc = s.argc; cli.argv_bytes = s.argv_bytes;
    if (s.argc <= RUN_ARGC && s.argv_bytes <= RUN_ARGS) {
      for (u32 i = 0; i < s.argc; ++i) cli.offsets[i] = v.word(i);
      for (u32 i = 0; i < s.argv_bytes; ++i) cli.bytes[i] = v.byte(strings + i);
    }
    return S_OK;
  }
  // Each role owns one reference until handle_open transfers it. Zero means
  // unbound, terminal-managed, or already installed.
  struct PendingStream {
    u32 reference;
    int acquire(HandleTable& owner, u32 handle, u32 role) {
      if (auto* file = handle_get(owner,handle,ObjType::FILE_STREAM,role ? FS_WRITE : FS_READ)) {
        ++file->refs;
        reference = (u32)(file-objects)+1;
        return S_OK;
      }
      int index = pipe_acquire(owner, handle, role != 0);
      if (index < 0) return index;
      reference = (u32)index + 1;
      return S_OK;
    }
    int install(HandleTable& child, u32 role, u32& target) {
      if (!reference) return S_OK;
      int h = handle_open(child, reference - 1, role ? 2 : 1);
      if (h < 0) return h;
      target = (u32)h;
      reference = 0;
      return S_OK;
    }
    void release() {
      if (reference) object_unref(reference - 1);
      reference = 0;
    }
  };
  typedef struct {
    CliInfo cli;
    StartupSnapshot startup;
    bool newGroup, directJob;
    u32 joinGroup;
    u32 pidOutput;
    void* session;
    void* childTerminal;
    u32 terminalRoles;
    u32 sessionId, manager, parent;
    char path[128];
    vfs::WorkingDirectory* cwd;
    vfs::NodeRef image;
    u32 deadline, timed;
    // Owned reader references, indexed by standard stream. The stdin reader
    // is also held here to measure consumption at completion.
    u32 readers[3], inputBytes, tail[2];
    u64 drained[2];
    u32 pending_directory, directory_rights;
    PendingStream streams[3];
  } RunData;
  static_assert(sizeof(RunData) <= PAGE_SIZE, "run metadata fits one page");
  static void run_free(RunData* run) {
    if (!run) {
      return;
    }
    run->startup.release();
    vfs::drop_cwd(run->cwd);
    vfs::release(run->image);
    if (run->pending_directory) {
      object_unref((int)run->pending_directory - 1);
    }
    for (int i = 0; i < 3; i++) {
      run->streams[i].release();
      if (run->readers[i]) object_unref(run->readers[i]-1);
    }
    object_cleanup_charge(mm::MaintenanceWork::Unmap);
    kpage_free(run);
  }
  static struct {
    int used, complete;
    bool leader, jobComplete, processReported, jobReported, inputCanceled;
    u32 parent, stopDetail;
    ProcessCompletion result;
    RunData* run;
  } completions[PROCESS_COMPLETIONS];
  void completionRelease(int index) {
    if (index >= 0 && index < PROCESS_COMPLETIONS) {
      run_free(completions[index].run);
      memset(&completions[index], 0, sizeof(completions[index]));
    }
  }
  [[clang::require_constant_initialization]] Process processes[MaxProcesses]{};
  Process* current;
  int currentThread = -1;
  static ids::IdentityPool<MaxProcesses, 7, 0x00ffffffu> processIds;
  static u32 transactionOwners[(MaxProcesses + 31) / 32], transactionNext;
  static void transactionIndex(Process& p, bool enabled) {
    const u32 slot = (u32)(&p - processes), bit = 1u << (slot % 32);
    if (enabled) { transactionOwners[slot / 32] |= bit; } else { transactionOwners[slot / 32] &= ~bit; }
  }
  bool transactionWork() { for (u32 word : transactionOwners) { if (word) { return true; } } return false; }

  Process* findProcess(u32 pid) {
    int slot = processIds.lookup(pid);
    if (slot < 0) { return nullptr; }
    Process& p = processes[slot];
    return p.life != ProcessLife::Empty && p.pid == pid ? &p : nullptr;
  }
  static void notifyParent(u32 pid) {
    auto* parent = findProcess(pid);
    if (parent && parent->life == ProcessLife::Live) {
      notify((u32)(parent-processes)+1, WaitReason::ANY_CHILD, true);
      if (parent->sessionId) terminal::jobChanged(parent->sessionId, pid);
    }
  }
  void jobResumed(u32 record) {
    completions[objects[record-1].value].stopDetail = 0;
  }
  void jobStopped(u32 record, u32 detail) {
    auto& c = completions[objects[record-1].value];
    c.stopDetail = detail;
    notify(record, WaitReason::COMPLETION, true);
    notifyParent(c.parent);
  }
#if PAVONIS_HP
  bool usersGone() {
    for (const auto& p : processes) if (p.pid) return false;
    return true;
  }
#endif
  static WaitQueue processCleanupWait{};
  void waitForProcessCleanup(u32 pid) {
    while (findProcess(pid)) {
      const u32 observed = processCleanupWait.epoch();
      if (!processCleanupWait.wait(observed)) { return; }
    }
  }
#ifdef PAVONIS_SHELL_BRIDGE
  static Process* completionProcess(const Object& object) {
    Process* process = findProcess(completions[object.value].result.pid);
    const u32 index = (u32)(&object - objects) + 1;
    return process && process->completion_object == index ? process : nullptr;
  }
#endif
  struct Tss {
    u32 backlink, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi, es, cs, ss, ds, fs, gs, ldt;
    u16 trap, ioMap;
  };
  static_assert(sizeof(Tss) == 104, "i386 TSS layout");
  static u32 gdt[14];
  static Tss tss, doubleFaultTss;
  alignas(16) static u8 doubleFaultStack[PAGE_SIZE];
  extern "C" void task_double_fault_entry();
  extern "C" void task_double_fault() {
    serial_log::emergency();
    pr_debug("TASK double fault pid="); pr_debug_hex(current ? current->pid : 0);
    const Thread* thread = current && currentThread >= 0 ? threads[currentThread] : nullptr;
    pr_debug(" tid="); pr_debug_hex(thread ? thread->tid : 0);
    pr_debug(" thread="); pr_debug_hex(thread ? thread->index : ~0u);
    pr_debug(" stack_slot="); pr_debug_hex(thread ? thread->kernelStack.slotNumber() : 0);
    pr_debug(" esp="); pr_debug_hex(tss.esp);
    pr_debug(" eip="); pr_debug_hex(tss.eip);
    pr_debug(" cr2="); pr_debug_hex(read_cr2()); pr_debug("\n");
    const Frame frame{tss.edi,tss.esi,tss.ebp,tss.esp,tss.ebx,tss.edx,tss.ecx,tss.eax,
                      8,0,tss.eip,tss.cs,tss.eflags};
    panic_exception(&frame,tss.esp,read_cr2());
    for (;;) { halt(); }
  }
  static void descriptor(int i, u32 base, u32 limit, u32 access, u32 flags) {
    gdt[i * 2] = (limit & 65535) | (base << 16);
    gdt[i * 2 + 1] = (base & 0xff000000) | ((base >> 16) & 255) | (access << 8) |
    (limit & 0xf0000) | (flags << 20);
  }
#ifdef PAVONIS_SHELL_BRIDGE
  static void testStreamRollback() {
    HandleTable owner{}, child{};
    // Leave just one free slot so stderr fails after stdout was transferred.
    int event = object_new(ObjType::EVENT, 0);
    int seed = handle_open(child, event, 1);
    if (seed < 0) { panic("Rollback seed", seed, 0); }
    for (u32 i = 2; i < HANDLES; ++i) {
      if (handle_duplicate(child, seed, 1) < 0) { panic("Rollback pressure", i, 0); }
    }
    PipePair pair{};
    PendingStream out{}, err{};
    u32 first=0, second=0;
    if (pipe_create(owner, 1, &pair) || out.acquire(owner,pair.write,1) ||
        err.acquire(owner,pair.write,2) || out.install(child,1,first) ||
        err.install(child,2,second)!=S_LIMIT || second || out.reference || !err.reference)
      panic("Stream installation rollback", first, second);
    handles_close(child);
    out.release();
    err.release();
    Object* writer = handle_get(owner,pair.write,ObjType::PIPE_WRITE,2);
    if (!writer || writer->refs!=1) panic("Stream owner reference", first, second);
    handle_close(owner,pair.write);
    handle_close(owner,pair.read);
  }
#endif
  void init(void) {
    initScheduler();
    KernelStack::selfTest();
    memset(gdt, 0, sizeof(gdt));
    descriptor(1, 0, 0xfffff, 0x9a, 12);
    descriptor(2, 0, 0xfffff, 0x92, 12);
    descriptor(3, 0, 0xfffff, 0xfa, 12);
    descriptor(4, 0, 0xfffff, 0xf2, 12);
    tss.ss0 = 0x10;
    tss.ioMap = sizeof(tss);
    descriptor(5, (u32)&tss, sizeof(tss) - 1, 0x89, 0);
    doubleFaultTss.cr3 = read_cr3();
    doubleFaultTss.eip = (u32)task_double_fault_entry;
    doubleFaultTss.eflags = 2;
    doubleFaultTss.esp = (u32)(doubleFaultStack + sizeof(doubleFaultStack));
    doubleFaultTss.cs = 0x08;
    doubleFaultTss.ss = doubleFaultTss.ds = doubleFaultTss.es = doubleFaultTss.fs = doubleFaultTss.gs = 0x10;
    doubleFaultTss.ioMap = sizeof(doubleFaultTss);
    descriptor(6, (u32)&doubleFaultTss, sizeof(doubleFaultTss) - 1, 0x89, 0);
    struct PACKED {
      u16 limit;
      u32 base;
    } p = {sizeof(gdt) - 1, (u32)gdt};
    __asm__ volatile("lgdt %0; mov $0x28,%%ax; ltr %%ax" ::"m"(p)
      : "eax", "memory");
    arch_double_fault_gate(0x30);
    object_tests();
#ifdef PAVONIS_SHELL_BRIDGE
    testStreamRollback();
#endif
    pr_debug("USER GDT/TSS ready, CPL3 selectors 1B/23, I/O denied\n");
  }
  static void serviceCleanupBudget(mm::MaintenanceBudget& budget, Process* selected = nullptr);
  void finishTermination(Process& p) {
    if (p.life != ProcessLife::Terminating) { return; }
    for (const auto& t : p.thread) { if (t.inKernel) { return; } }
    abandonProcess(p);
  }
  void abandonProcess(Process& p) {
    if (p.life == ProcessLife::Cleaning) { return; }
    {
      sync::IrqGuard guard;
      if (p.life == ProcessLife::Terminating) {
        if (!terminatingProcesses) { panic("Termination count underflow", p.pid, 0); }
        --terminatingProcesses;
      }
      p.life = ProcessLife::Cleaning;
    }
    p.space.closing = true;
    p.cleanup.phase = p.cleanup.groupBarrier == p.pid && p.pid ? CleanupPhase::Group : CleanupPhase::Transaction;
    p.cleanup.expectedLow = p.space.lowUserPages; p.cleanup.initialPages = p.space.pages_used;
    p.cleanup.pages.address = p.space.layout.begin;
    p.cleanup.lowBefore = mm::page_pool_low().free; p.cleanup.highBefore = mm::page_pool_high().free;
    p.cleanup.freeBefore = free_pages;
    p.cleanup.objects.releasedLow = p.cleanup.objects.releasedHigh = 0;
    memory_maintenance_stats.releasedLow += p.space.transaction.releasedLow;
    memory_maintenance_stats.releasedHigh += p.space.transaction.releasedHigh;
    p.space.transaction.releasedLow = p.space.transaction.releasedHigh = 0; transactionIndex(p, false);
    revokeReclaim(p); detachProcess(p); queueReap(p);
  }
  static void abortBuild(Process& p) {
    // The unpublished initial thread cannot be running. Return its prepared
    // stack before handing address-space rollback to the bounded cleanup path.
    if (p.mainThread) { releaseThreadStack(*p.mainThread); }
    abandonProcess(p);
    mm::MaintenanceStats stats{}; mm::MaintenanceBudget batch{}; batch.begin(stats);
    serviceCleanupBudget(batch, &p);
    object_cleanup_step(batch);
    if (p.life == ProcessLife::Cleaning) { serviceCleanupBudget(batch, &p); }
  }
  extern "C" u64 task_cycles_per_tick;
  static u64 cycles(const Process& p) {
    u64 total = p.retiredCycles;
    for (const auto& thread : p.thread) { total += thread.runCycles; }
    return total;
  }
  static u64 divide(u64 value, u64 divisor, u64* remainder = nullptr) {
    u64 result = 0, rest = 0;
    for (u32 bit = 64; bit; --bit) {
      const bool carry = (rest >> 63) != 0;
      rest = (rest << 1) | ((value >> (bit - 1)) & 1);
      if (carry || rest >= divisor) { rest -= divisor; result |= 1ull << (bit - 1); }
    }
    if (remainder) { *remainder = rest; } return result;
  }
  static u64 microseconds(u64 value) {
    if (!task_cycles_per_tick) { return 0; }
    u64 remainder; const u64 whole = divide(value, task_cycles_per_tick, &remainder);
    return whole * 10000u + divide(remainder * 10000u, task_cycles_per_tick);
  }
  static u64 userTime(const Process& p, u64 total) {
    const u64 samples = p.userSamples + p.kernelSamples;
    if (!samples) { return 0; } // No sampled evidence: conservatively classify as kernel.
    u64 remainder; const u64 whole = divide(total, samples, &remainder);
    return whole * p.userSamples + divide(remainder * p.userSamples, samples);
  }
  void endSession(u32 identity) {
    if (!identity) { return; }
    for (auto& p : processes) {
      if (p.pid && p.sessionId == identity) { p.retire(PROCESS_CANCELED, 0, 0, Process::TerminationSource::Session); }
    }
  }
  // A canceled member still counts until its final cleanup publication.
  // Never release a partial pipeline in that interval.
  bool groupReadyToStart(u32 session, u32 group, u32 members) {
    u32 parked=0;
    for (const auto& p : processes) {
      if (p.sessionId==session && p.group_id==group &&
          p.life==ProcessLife::Live && p.jobStopped) ++parked;
    }
    return parked && parked==members;
  }
  // No blocking operations here. Existing kernel activations keep their
  // wait links and deadlines. Ready users park when dequeued for dispatch.
  void setGroupStopped(u32 session, u32 group, bool stopped) {
    if (!group) { return; }
    for (auto& p : processes) {
      if (p.life != ProcessLife::Live || p.sessionId != session || p.group_id != group) { continue; }
      sync::IrqGuard guard;
      p.jobStopped = stopped;
      if (!stopped) {
        while (auto* t = p.parked.pop()) { enqueueReady(*t); }
      }
    }
  }
  int cancelGroup(u32 session, u32 group, bool input) {
    if (!session || !group) { return S_NOTFOUND; }
    bool found = false;
    for (auto& p : processes) {
      if (p.life == ProcessLife::Live && p.sessionId == session && p.group_id == group) {
        found = true;
        p.retire(PROCESS_CANCELED, 0, 0, input ? Process::TerminationSource::Input
                                              : Process::TerminationSource::Manager);
      }
    }
    return found ? S_OK : S_NOTFOUND;
  }
  static bool canManage(const Process& caller, const Process& target) {
    return (caller.pid && target.parentPid == caller.pid) ||
      (target.sessionId && target.sessionManager == caller.pid);
  }
  static int manage(u32 pid) {
    Process* target = findProcess(pid);
    if (!target) { return S_NOTFOUND; }
    if (!canManage(*current, *target)) { return S_DENIED; }
    target->retire(PROCESS_CANCELED, 0, 0, Process::TerminationSource::Manager); return S_OK;
  }
  static void publishCleanup(Process& p) {
    const u64 totalCycles = cycles(p);
    Process* parent = findProcess(p.parentPid);
    (parent ? *parent : kernelProcess).childCycles += totalCycles + p.childCycles;
    const u32 record = p.completion_object;
    if (!record) { return; }
    p.completion_object = 0;
    if (p.pid) {
      const int slot = objects[record - 1].value;
      completions[slot].result = ProcessCompletion{sizeof(ProcessCompletion), 2, p.pid, p.reason,
        p.reason == PROCESS_EXITED ? p.code : 0, p.fault_vector, p.terminationSource == Process::TerminationSource::Reclaim ? (u32)PROCESS_DETAIL_OOM : p.completionDetail, p.reason == PROCESS_FAULTED ? p.faultEip : 0,
        static_cast<u64>(static_cast<u32>(ticks - p.startedTick)) * 10000u,
        microseconds(totalCycles), userTime(p, microseconds(totalCycles)),
        microseconds(totalCycles) - userTime(p, microseconds(totalCycles)), microseconds(p.childCycles)};
      completions[slot].complete = 1;
      bool inputCanceled = false;
      const u32 job = terminal::processFinished(p.sessionId, p.group_id, completions[slot].result, inputCanceled);
      if (job) {
        auto& leader = completions[objects[job - 1].value];
        leader.jobComplete = true;
        leader.inputCanceled = inputCanceled;
        leader.stopDetail = 0;
        if (job != record) notifyParent(leader.parent);
        if (job != record) { notify(job, WaitReason::COMPLETION, true); }
        object_unref(job - 1);
      }
      auto* run=completions[slot].run;
      if (run && run->readers[0]) {
        // Freeze the result boundary even if a descendant holds a writer.
        run->inputBytes-=pipe_pending(&objects[run->readers[0]-1]);
        for (u32 i=0;i<2;++i) run->tail[i]=pipe_pending(&objects[run->readers[i+1]-1]);
      }
      notify(record, WaitReason::COMPLETION, true);
      notifyParent(completions[slot].parent);
      terminal::completionPublished(p.consoleCompletion, p.pid);
    }
    object_unref((int)record - 1);
  }
  static bool reclaimEligible(const Process& process);
  static void resumeObjectCleanup(void* context) {
    auto& p = *static_cast<Process*>(context);
    if (p.life != ProcessLife::Cleaning) { panic("Object cleanup wake lifetime", p.pid, 0); }
    queueReap(p);
  }
  static bool cleanupBatch(Process& p, mm::MaintenanceBudget& budget) {
    using Work = mm::MaintenanceWork;
    auto& c = p.cleanup;
    if (c.groupBarrier && c.groupBarrier != p.pid) {
      auto* leader = findProcess(c.groupBarrier);
      if (leader && (leader->life == ProcessLife::Terminating || leader->cleanup.phase == CleanupPhase::Group)) { return false; }
    }
    ObjectReleaseScope scope(&c.objects, &budget);
    while (budget.available(4)) {
      switch (c.phase) {
        case CleanupPhase::Group: {
          if (c.slot == MaxProcesses) { c.slot = 0; c.phase = CleanupPhase::Transaction; break; }
          budget.take(Work::Owner);
          auto& peer = processes[c.slot];
          if (!budget.owners(peer.threadCount)) { return false; }
          ++c.slot;
          if (peer.group_id == p.group_id && reclaimEligible(peer)) {
            // Every group member is revoked before any member closes its handles.
            ObjectReleaseScope peerScope(&peer.cleanup.objects, &budget);
            peer.reclaimPeer = true; peer.retire(PROCESS_KILLED, 0, 0, Process::TerminationSource::Reclaim);
            if (peer.life == ProcessLife::Live) { panic("Group member retained user eligibility", p.pid, peer.pid); }
            peer.cleanup.groupBarrier = p.pid;
          }
          break;
        }
        case CleanupPhase::Transaction:
          if (!mm::range_abort_step(p.space, budget)) { return false; }
          c.phase = CleanupPhase::Threads; break;
        case CleanupPhase::Threads: {
          Thread* t = p.thread.first;
          if (!t) { c.slot = 0; c.phase = CleanupPhase::Handles; break; }
          if (t->inKernel) { panic("Cleanup before kernel unwind", p.pid, t->index); }
          if (!budget.available(4 + t->kernelStack.pageCount())) { return false; }
          budget.take(Work::Unmap, t->kernelStack.pageCount());
          budget.take(Work::Owner);
          t->cancel(); t->dropJoinRecord(); releaseThread(*t); break;
        }
        case CleanupPhase::Handles:
          c.slot = p.handles.nextSlot(c.slot);
          if (c.slot == HANDLES) { c.slot = 0; c.phase = CleanupPhase::Interactive; break; }
          if (!budget.available(64)) { return false; }
          if (handle_close(p.handles, p.handles.tokenAt(c.slot)) != S_OK) {
            panic("Process handle cleanup", p.pid, c.slot);
          }
          ++c.slot; break;
        case CleanupPhase::Interactive:
#if PAVONIS_REMOTE
          if (p.installedImage.valid()) {
            budget.take(Work::Owner);
            vfs::release(p.installedImage);
            break;
          }
#endif
          if (p.cwd) {
            budget.take(Work::Unmap);
            if (!vfs::drop_cwd_step(p.cwd)) { break; }
          }
          c.phase = CleanupPhase::Vmas; c.node = p.space.vma_root; break;
        case CleanupPhase::Vmas: {
          auto* n = c.node;
          if (!n) { c.phase = CleanupPhase::Allocations; break; }
          budget.take(Work::Vma);
          if (n->left) { c.node = n->left; break; }
          if (n->right) { c.node = n->right; break; }
          budget.take(Work::Index); budget.take(Work::Unmap);
          forgetReclaim(p, *n);
          c.node = n->parent;
          if (!c.node) { p.space.vma_root = nullptr; }
          else if (c.node->left == n) { c.node->left = nullptr; }
          else { c.node->right = nullptr; }
          kfree(n); break;
        }
        case CleanupPhase::Allocations:
          if (p.space.allocations) {
            budget.take(Work::Unmap);
            auto* record = p.space.allocations; p.space.allocations = record->next; kfree(record); break;
          }
          p.space.allocationCount = p.space.anonFragments = p.space.reservedPages = 0;
          c.phase = CleanupPhase::Paging; break;
        case CleanupPhase::Paging:
          if (!paging_user_release_step(p.space.pd, c.pages, p.space.layout.end, true, budget)) { return false; }
          if (c.expectedLow != c.pages.freed.low || c.initialPages > c.pages.freed.total()) {
            panic("Cleanup mapping ownership", c.expectedLow, c.pages.freed.low);
          }
          p.space.lowUserPages = p.space.lowAnonPages = p.space.pages_used = p.space.stackPages = p.space.mainStackPages = p.space.residentPages = 0;
          c.phase = CleanupPhase::Objects; break;
        case CleanupPhase::Objects:
          if (c.objects.pending) { return false; }
          c.slot = 0; c.phase = CleanupPhase::Family; break;
        case CleanupPhase::Family:
          while (c.slot < MaxProcesses) {
            if (!budget.take(mm::MaintenanceWork::Owner)) { return false; }
            Process& child = processes[c.slot++];
            if (p.pid && child.parentPid == p.pid) { child.parentPid = 0; }
          }
          c.phase = CleanupPhase::Publish;
          break;
        case CleanupPhase::Publish:
          publishCleanup(p); c.phase = CleanupPhase::Final; break;
        case CleanupPhase::Final: return !c.objects.pending;
        default: panic("Invalid cleanup phase", p.pid, (u32)c.phase);
      }
    }
    return false;
  }
  static void serviceCleanupBudget(mm::MaintenanceBudget& budget, Process* selected) {
    Process* p = selected ? selected : takeReap();
    if (selected && p->reapLink.owner) { p->reapLink.owner->erase(*p); }
    if (!p) { return; }
#ifdef PAVONIS_SHELL_BRIDGE
    if (p->space.pd) {
      if (p->cacheAdmissionProbe) { mmtest::restoreWatermarks(p->space.pd); }
      mmtest::clear(p->space.pd);
    }
#endif
    const u32 low = mm::page_pool_low().free, high = mm::page_pool_high().free;
    ++memory_maintenance_stats.cleanupRounds;
    const bool done = cleanupBatch(*p, budget);
    auto& c = p->cleanup;
    c.releasedLow += mm::page_pool_low().free - low; c.releasedHigh += mm::page_pool_high().free - high;
    if (!done) {
      sync::IrqGuard guard;
      if (c.objects.pending && (c.phase == CleanupPhase::Objects || c.phase == CleanupPhase::Final)) {
        c.objects.resume = resumeObjectCleanup; c.objects.waiter = p;
      } else { queueReap(*p); }
      return;
    }
    const u32 lowFreed = c.releasedLow + c.objects.releasedLow, highFreed = c.releasedHigh + c.objects.releasedHigh;
    memory_maintenance_stats.releasedLow += lowFreed; memory_maintenance_stats.releasedHigh += highFreed;
    if (c.reclaimLog || p->reclaimPeer) {
      pr_debug(p->reclaimPeer ? "MEM reclaim peer pid=" : "MEM reclaim pid="); pr_debug_hex(p->pid);
      if (p->reclaimPeer) { pr_debug(" group="); pr_debug_hex(p->group_id); }
      else {
        pr_debug(" priority="); pr_debug_hex((u32)(i32)p->reclaimScore);
        pr_debug(" pages="); pr_debug_hex(c.initialPages);
      }
      pr_debug(" pass="); pr_debug_hex(task_schedule_stats.passes);
      if (!p->reclaimPeer) {
        pr_debug(" before="); pr_debug_hex(c.freeBefore);
        pr_debug(" after="); pr_debug_hex(c.freeBefore + lowFreed + highFreed);
      }
      pr_debug(" low_before="); pr_debug_hex(c.lowBefore);
      pr_debug(" low_after="); pr_debug_hex(c.lowBefore + lowFreed);
      pr_debug(" high_before="); pr_debug_hex(c.highBefore);
      pr_debug(" high_after="); pr_debug_hex(c.highBefore + highFreed); pr_debug("\n");
    }
    const u32 pid = p->pid, slot = (u32)(p - processes);
    memset((void*)p, 0, sizeof(*p));
    if (pid ? !processIds.release(pid) : !processIds.abort(slot)) { panic("PID cleanup release", pid, slot); }
    if (!pid) { ++identifier_stats.abortedProcesses; ++memory_maintenance_stats.cleanupAborted; }
    else { ++memory_maintenance_stats.cleanupFinished; }
    processCleanupWait.notifyAll();
  }
  void serviceCleanup() { serviceCleanupBudget(maintenanceBudget); }
  static mm::PageReservation* reservationFor(Process* p, u32 va) {
    if (p != current || currentThread < 0) { return nullptr; }
    auto& request = threads[currentThread]->memory;
    return request.active() && request.page == va && request.space == &p->space && request.lifetime == p->space.identity
      ? static_cast<mm::PageReservation*>(&request) : nullptr;
  }
  static mm::UserPageAllocation allocateStartupPage(Process* p, u32 va, int write) {
    return p->space.allocate(va, write);
  }
  using mm::VmaNode;
  using mm::VmaType;

  static u32 unmap_user_pages(Process* p, u32 base, u32 end, bool anonymous = false) {
    const auto freed = paging_user_unmap(p->space.pd, base, end);
    if (freed.low > p->space.lowUserPages) {
      panic("Low user page count", freed.low, p->space.lowUserPages);
    }
    p->space.lowUserPages -= freed.low;
    p->space.residentPages -= freed.total();
    if (anonymous) {
      if (freed.low > p->space.lowAnonPages) { panic("Low anonymous page count", p->pid, freed.low); }
      p->space.lowAnonPages -= freed.low;
      if (freed.low) { refreshLowReclaim(*p); }
    }
    return freed.total();
  }

  static bool insertRegion(Process* p, VmaNode* n) {
    if (!p->space.insert(n)) { return false; }
    refreshReclaim(*p, *n); return true;
  }
  static bool removeRegion(Process* p, VmaNode* n) {
    if (!n) { return false; }
    forgetReclaim(*p, *n);
    return p->space.remove(n);
  }
  static VmaNode* anon_region(Process* p, u32 base) {
    if (!base || !page_aligned(base)) { return nullptr; }
    VmaNode* region = mm::vma_find_exact(p->space.vma_root, base / PAGE_SIZE);
    return region && region->type == VmaType::Anonymous && region->allocation &&
      region->allocation->basePage == base / PAGE_SIZE ? region : nullptr;
  }
  static bool can_purge(const VmaNode& region) { return canPurge(region); }
  static void schedule_purge(const VmaNode& region) {
    if (can_purge(region)) {
      requestPurge();
    }
  }
  static bool backgroundPressure(const Process& p) {
    return p.reclaimScore >= (i16)ReclaimClass::Background &&
           mm::page_watermark() != mm::PageWatermark::Normal;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  // Arm inside the validated syscall, before the scheduler can drain the
  // test deficit. Only the packaged strict reclaim probe can select this.
  static void admissionProbe(Process& p) {
    if (!p.cacheAdmissionProbe) { return; }
    const auto s = mm::cache::stats();
    const u32 deficit = p.cacheAdmissionProbe == 1 ? 2 :
        s.high.resident + s.low.resident + s.metadataPages + 1;
    if (!mmtest::overrideWatermarks(0, free_pages + deficit, p.space.pd)) {
      panic("cache admission test thresholds", deficit, free_pages);
    }
  }
#endif

  // The request has passed validation but owns no reservation or locks yet.
  // Bound the attempt by the initial queue size, including a possible extra
  // tree mutation for the last page of each file. Never purge user memory.
  static int reclaimForAdmission(Process& p) {
    const auto s = mm::cache::stats();
    u32 remaining = 2 * (s.low.reclaimable() + s.high.reclaimable());
    while (backgroundPressure(p)) {
      if (!remaining) { return S_NOMEM; }
      --remaining;
      mm::MaintenanceBudget budget{};
      budget.begin(memory_maintenance_stats);
      budget.turn();
      const auto progress = mm::cache::reclaim(mm::cache::Pressure::Global, budget);
      budget.finish();
      if (progress == mm::cache::Progress::Empty) { return S_NOMEM; }
      if (!cooperate()) { return S_CLOSED; }
      UACCESS_TRY(awaitUserAccess());
    }
    ++mm::cache::reclaimed.admissions;
    return S_OK;
  }

  static u32 anon_map(Process* p, u32 bytes) {
    if (!bytes || !page_ceil_with_checked(bytes, &bytes)) { return S_INVALID; }
    auto& space = p->space;
    const u32 pages = bytes / PAGE_SIZE;
    u32 basePage;
#ifdef PAVONIS_SHELL_BRIDGE
    if (pages == 17) { admissionProbe(*p); }
#endif
    for (;;) {
      if (space.anonFragments >= space.policy.fragments || space.allocationCount >= space.policy.allocations ||
          bytes > ANON_MAX_BYTES || space.reservedPages > space.policy.reservedPages || pages > space.policy.reservedPages - space.reservedPages) {
        noteMemoryFailure(0, false, UserPageStatus::QuotaLimit); return S_LIMIT;
      }
      if (!space.findAnonymous(pages, basePage)) { noteMemoryFailure(0, false, UserPageStatus::AddressLimit); return S_LIMIT; }
      if (!backgroundPressure(*p)) { break; }
      const int result = reclaimForAdmission(*p);
#ifdef PAVONIS_SHELL_BRIDGE
      if (p->cacheAdmissionProbe) { mmtest::restoreWatermarks(p->space.pd); }
#endif
      if (result != S_OK) {
        if (result == S_NOMEM) { noteMemoryFailure(0, false, UserPageStatus::Admission); }
        return result;
      }
    }
    auto* allocation = space.createAllocation(basePage, pages);
    if (!allocation) { noteMemoryFailure(0, false, UserPageStatus::MetadataNoMemory); return S_LIMIT; }
    auto* region = static_cast<VmaNode*>(kmalloc(sizeof(VmaNode)));
    if (!region) { space.releaseAllocation(allocation); return S_LIMIT; }
    *region = VmaNode{basePage, pages, 0, 0, 0, VmaType::Anonymous};
    region->allocation = allocation;
    region->setFlag(VmaNode::Flag::Read, true); region->setFlag(VmaNode::Flag::Write, true);
    if (!insertRegion(p, region)) { kfree(region); space.releaseAllocation(allocation); return S_LIMIT; }
    return basePage * PAGE_SIZE;
  }
  static bool transactionHeld(Process& p);
  static bool executeRangeBatch(Process& p, mm::MaintenanceBudget& budget);
  static void completeTransaction(Process& p);
  static int startRange(mm::TransactionKind kind, u32 base, u32 bytes, u32 protection = 0) {
    const bool whole = kind == mm::TransactionKind::UnmapAllocation;
    const bool write = protection == (u32)MemoryProtection::ReadWrite;
    if (!base || !page_aligned(base) || (!whole && (!bytes || !page_aligned(bytes) || !current->space.layout.anonymousRange(base, bytes))) ||
        (kind == mm::TransactionKind::Protect && !write && protection != (u32)MemoryProtection::Read)) { return S_INVALID; }
    // A new exclusive transaction cannot immediately freeze the cohort just
    // released by its predecessor. Give the ready FIFO one turn before closing;
    // a competing transaction during that turn requires fresh admission.
    do {
      UACCESS_TRY(awaitUserAccess());
      if (current->rangeAdmissionYield && suspendCurrent() == SleepResult::Terminated) { return S_CLOSED; }
    } while (accessClosed(*current));
    mm::begin_range(current->space, {kind, base, whole ? base : base + bytes, write, true, kind == mm::TransactionKind::UnmapRange}, currentThread);
#ifdef PAVONIS_SHELL_BRIDGE
    if (current->space.traceRange) { pr_debug("MEM range prepare pid="); pr_debug_hex(current->pid); pr_debug("\n"); }
#endif
    while (current->life == ProcessLife::Live) {
      if (transactionHeld(*current)) {
        WaitQueue pause{};
        if (!pause.wait(pause.epoch(), ticks + 1)) { return S_CLOSED; }
        continue;
      }
      // Finish the local batch before switching; its accounting never spans another owner.
      mm::MaintenanceBudget budget{};
      budget.begin(memory_maintenance_stats); budget.turn();
      const bool done = executeRangeBatch(*current, budget);
      budget.finish();
      if (done) {
        const int result = current->space.transaction.result;
        completeTransaction(*current); return result;
      }
      if (!cooperate()) { return S_CLOSED; }
    }
    return S_CLOSED;
  }

  static int anon_purgeable(Process* p, u32 base, AnonPurgeableOp operation) {
    VmaNode* region = anon_region(p, base);
    if (!region) { return S_INVALID; }
    switch (operation) {
      case AnonPurgeableOp::Clear:
        if (region->lock_count) { return S_BUSY; }
        region->setFlag(VmaNode::Flag::Purgeable, false);
        refreshReclaim(*p, *region);
        return S_OK;
      case AnonPurgeableOp::Mark:
        if (region->allocation->fragments != 1) { return S_INVALID; }
        if (!region->hasFlag(VmaNode::Flag::Write)) { return S_INVALID; }
        if (region->hasFlag(VmaNode::Flag::Purgeable) && region->hasFlag(VmaNode::Flag::Purged)) {
          if (!region->lock_count) { return S_BUSY; }
          // A locked owner may acknowledge that it rebuilt the contents.
          region->setFlag(VmaNode::Flag::Purged, false);
        }
        if (!region->hasFlag(VmaNode::Flag::Purgeable)) {
          region->setFlag(VmaNode::Flag::Purgeable, true);

          schedule_purge(*region);
        }
        refreshReclaim(*p, *region);
        return S_OK;
      case AnonPurgeableOp::Query:
        return region->hasFlag(VmaNode::Flag::Purged) ? S_CHANGED : S_OK;
    }
    return S_INVALID;
  }

  static int anon_lock(Process* p, u32 base, bool lock) {
    VmaNode* region = anon_region(p, base);
    if (!region || !region->hasFlag(VmaNode::Flag::Purgeable)) { return S_INVALID; }
    if (lock) {
      if (region->lock_count == 0xffffu) { return S_LIMIT; }
      ++region->lock_count;
    } else {
      if (!region->lock_count) { return S_INVALID; }
      --region->lock_count;
      if (!region->lock_count) {

        schedule_purge(*region);
      }
    }
    refreshReclaim(*p, *region);
    return S_OK;
  }

  UserPageStatus resolveUserPage(Process& p, u32 page, bool write, bool populate) {
    const auto low = p.space.lowUserPages, pages = p.space.pages_used;
    const auto result = p.space.prepare(page, write, populate, reservationFor(&p, page));
    if (low != p.space.lowUserPages) { refreshLowReclaim(p); }
    if (pages != p.space.pages_used) {
      auto* region = mm::vma_find(p.space.vma_root, page / PAGE_SIZE);
      refreshReclaim(p, *region);
      if (can_purge(*region)) { requestPurge(); }
    }
    return result;
  }
  mm::AddressSpace* userAddressSpace(const u32* pd) {
    return current && current->space.pd == pd ? &current->space : nullptr;
  }
  int prepareUserPage(u32* pd, u32 page, bool write) {
    auto* space = userAddressSpace(pd);
    if (!space) { return S_INVALID; }
    auto status = resolveUserPage(*current, page, write);
    if (status != UserPageStatus::Ok && !threads[currentThread]->deferMemory) { status = recoverUserPage(page, write, status); }
    noteMemoryFailure(page, write, status);
    if (status == UserPageStatus::Ok) { return S_OK; }
    if (status == UserPageStatus::Blocked) { return S_AGAIN; }
    if (status == UserPageStatus::QuotaLimit) { return S_LIMIT; }
    return status == UserPageStatus::DataNoMemory || status == UserPageStatus::TableNoMemory ? S_NOMEM : S_INVALID;
  }
  static int register_mapping(Process* p, u32 base, u32 bytes, VmaType type, bool writable, bool code = false) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (mmtest::fail(p->space.pd, mmtest::Stage::Vma)) { return S_NOMEM; }
#endif
    auto* node = static_cast<VmaNode*>(kmalloc(sizeof(VmaNode)));
    if (!node) { return S_NOMEM; }
    *node = VmaNode{base / PAGE_SIZE, bytes / PAGE_SIZE, 0, 0, 0, type};
    node->setFlag(VmaNode::Flag::Read, type != VmaType::Guard);
    node->setFlag(VmaNode::Flag::Write, writable);
    node->setFlag(VmaNode::Flag::Execute, code);
    if (!insertRegion(p, node)) {
      kfree(node);
      return S_INVALID;
    }
    return S_OK;
  }
  static int mapStartup(Process* p, StartupSnapshot& v, u32 argBytes) {
    auto& d = v.info;
    const u32 count = (d.bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    u32 first;
    if (!mm::vma_find_gap(p->space.vma_root, USER_BASE / PAGE_SIZE, USER_ARGUMENTS / PAGE_SIZE, count, first))
      return S_NOMEM;
    d.argv = first * PAGE_SIZE;
    d.envp = d.argv + 4 * (d.argc + 1);
    const u32 strings = d.envp + 4 * (d.envc + 1);
    for (u32 i = 0; i < d.argc; ++i) v.word(i) += strings;
    for (u32 i = 0; i < d.envc; ++i) v.word(d.argc + 1 + i) += strings + argBytes;
    int status = register_mapping(p, d.argv, count * PAGE_SIZE, VmaType::Startup, true);
    if (status) return status;
    for (u32 i = 0; i < count; ++i) {
      auto page = allocateStartupPage(p, d.argv + i * PAGE_SIZE, 1).page;
      if (!page) return S_NOMEM;
      void* target = kmap(page);
      memcpy(target, v.pages[i], PAGE_SIZE);
      kunmap(target);
      kpage_free(v.pages[i]);
      v.pages[i] = nullptr;
    }
    return S_OK;
  }
  static void remove_stack_vma(Process* p, u32 base, VmaType type) {
    VmaNode* node = mm::vma_find_exact(p->space.vma_root, base / PAGE_SIZE);
    if (!node || node->type != type || !removeRegion(p, node)) {
      panic("User stack VMA ownership", p->pid, base);
    }
    kfree(node);
  }
  static void release_user_stack(Process* p, u32 top, u32 bytes) {
    const u32 start = top - bytes;
    auto* region = mm::vma_find_exact(p->space.vma_root, start / PAGE_SIZE);
    if (!region || region->type != VmaType::Stack) { panic("User stack ownership", p->pid, top); }
    auto& pages = region->hasFlag(VmaNode::Flag::MainStack) ? p->space.mainStackPages : p->space.stackPages;
    const u32 released = unmap_user_pages(p, start, top);
    if (released != region->resident || released > pages) { panic("User stack backing", p->pid, top); }
    pages -= released;
    remove_stack_vma(p, start, VmaType::Stack);
    remove_stack_vma(p, start - UserStackGuardBytes, VmaType::Guard);
  }
  static int alloc_user_stack(Process* p, u32 top, u32 bytes) {
    const u32 start = top - bytes;
    const u32 guard = start - UserStackGuardBytes;
    const int guardStatus = register_mapping(p, guard, UserStackGuardBytes, VmaType::Guard, false);
    if (guardStatus != S_OK) { return guardStatus; }
    const int stackStatus = register_mapping(p, start, bytes, VmaType::Stack, true);
    if (stackStatus != S_OK) {
      remove_stack_vma(p, guard, VmaType::Guard);
      return stackStatus;
    }
    auto* stack = mm::vma_find_exact(p->space.vma_root, start / PAGE_SIZE);
    stack->setFlag(VmaNode::Flag::MainStack, top == USER_MAIN_STACK_TOP);
    const auto status = p->space.prepare(top - PAGE_SIZE, true, true);
    if (status != UserPageStatus::Ok) {
      release_user_stack(p, top, bytes);
      return status == UserPageStatus::QuotaLimit ? S_LIMIT : S_NOMEM;
    }
    return S_OK;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  static void check_launch_mappings(Process* p) {
    u32 count = 0;
    for (auto* node = mm::vma_first(p->space.vma_root); node; node = mm::vma_next(node)) {
      const bool guard = node->type == VmaType::Guard;
      if (guard && node->flags) { panic("Launch Guard VMA permissions", node->startPage, node->flags); }
      const u32 flags = guard ? 0 : PAGE_PRESENT | PAGE_USER | (node->hasFlag(VmaNode::Flag::Write) ? PAGE_WRITE : 0);
      for (u32 i = 0; i < node->pageCount; ++i) {
        const u32 va = (node->startPage + i) * PAGE_SIZE;
        const bool absent = node->type == VmaType::Bss || (node->type == VmaType::Stack && i + 1 < node->pageCount);
        if (!absent && !guard) { ++count; }
        if (paging_user_flags(p->space.pd, va) != (absent ? 0u : flags)) { panic("Launch VMA permissions", va, flags); }
      }
    }
    if (count != paging_user_count(p->space.pd, USER_BASE, USER_END)) { panic("Launch VMA coverage", count, p->pid); }
    pr_debug("Launch VMA coverage passed\n");
  }
  /* Test-only mappings for the strict paging probe on the read-only boot disk. */
  static int paging_probe_setup(Process* p, int exhaust) {
    const u32 boundary = (pde_index(USER_DYNAMIC_BASE) + 1) * TABLE_BYTES;
    const u32 cross = boundary - PAGE_SIZE;
    const u32 high = USER_DYNAMIC_END - PAGE_SIZE;
    if (!allocateStartupPage(p, cross, 1).page || !allocateStartupPage(p, boundary, 1).page) {
      return S_NOMEM;
    }

    u32 before = free_pages;
    if (allocateStartupPage(p, cross, 0).status != UserPageStatus::Invalid || free_pages != before) {
      return S_INVALID;
    }
    if (!allocateStartupPage(p, high, 0).page) {
      return S_NOMEM;
    }
    unmap_user_pages(p, high, high + PAGE_SIZE);
    if (free_pages != before) {
      return S_INVALID;
    }
    if (!exhaust) {
      if (!allocateStartupPage(p, high, 0).page) { return S_NOMEM; }
      int status = register_mapping(p, cross, PAGE_SIZE, VmaType::Probe, true);
      if (status != S_OK) { return status; }
      status = register_mapping(p, boundary, PAGE_SIZE, VmaType::Probe, true);
      if (status != S_OK) { return status; }
      return register_mapping(p, high, PAGE_SIZE, VmaType::Probe, false);
    }

    // 数据页实际分配成功，仅使此页目录的下一次页表分配失败，检查回滚。
    mmtest::arm(p->space.pd, mmtest::Stage::Table, 0);
    const bool failed_cleanly = allocateStartupPage(p, high, 0).status == UserPageStatus::TableNoMemory &&
                                !paging_user_flags(p->space.pd, high);
    if (!failed_cleanly || free_pages != before) {
      return S_INVALID;
    }
    pr_debug("PAGING probe table OOM rollback passed\n");
    return S_NOMEM;
  }
#endif
  void pipeWake(const Object* endpoint) {
    const u32 object = (u32)(endpoint - objects) + 1;
    const WaitReason reason = endpoint->type == ObjType::PIPE_WRITE
      ? WaitReason::PIPE_READ : WaitReason::PIPE_WRITE;
    if (!endpoint->refs) {
      notify(object, reason, true);
      return;
    }
    u32 peer = pipe_peer(endpoint);
    if (peer) {
      const u32 flags = (u32)pipe_ready(&objects[peer - 1]);
      if (flags & (STREAM_READABLE | STREAM_WRITABLE)) {
        notify(object, reason);
      }
    }
  }
  static int launch_policy(const char*, u32, const char*, u32, int, bool console = false,
                           bool* adopted = nullptr);
#ifdef PAVONIS_SHELL_BRIDGE
  int launch(const char* path, u32 caps) {
    return launchArgs(path, caps, "");
  }
  int launchArgs(const char* path, u32 caps, const char* arguments) {
    return launch_policy(path, caps, arguments, PROCESS_COMPAT, -1);
  }
  int launchStrict(const char* path, const char* arguments) {
    return launch_policy(path, 0, arguments, PROCESS_STRICT, -1);
  }
#endif
  static int loadSegment(Process* p, ExecutableSource& source, const xqtb::Segment& seg, bool write) {
    if (!seg.memoryBytes) return S_OK;
    u32 fileEnd, memoryEnd;
    if (!page_ceil_with_checked(seg.fileBytes, &fileEnd) ||
        !page_ceil_with_checked(seg.memoryBytes, &memoryEnd)) return S_INVALID;
    for (u32 offset = 0; offset < seg.fileBytes; offset += PAGE_SIZE) {
      phys_t page = allocateStartupPage(p, seg.address + offset, write).page;
      if (!page) return S_NOMEM;
      // Fresh frames are zeroed. Never copy sections following p_filesz.
      const u32 remaining = seg.fileBytes - offset;
      const u32 length = remaining < PAGE_SIZE ? remaining : PAGE_SIZE;
      int status = source.read(u64(seg.offset) + offset, source.buffer, length);
      if (status != S_OK) return status;
      void* mapped = kmap(page);
      memcpy(mapped, source.buffer, length);
      kunmap(mapped);
    }
    int status = fileEnd ? register_mapping(p, seg.address, fileEnd, VmaType::Image, write, !write) : S_OK;
    if (status == S_OK && memoryEnd > fileEnd)
      status = register_mapping(p, seg.address + fileEnd, memoryEnd - fileEnd, VmaType::Bss, true);
    return status;
  }

  // Each launch owns its executable source across sleeping VFS reads.
  static int launch_policy(const char* path, u32 caps, const char* arguments,
    u32 policy, int completion, bool console, bool* adopted) {
    RunData* sourceRun=completion>=0?completions[objects[completion].value].run:nullptr;
    ExecutableSource source;
    int sourceStatus=source.open(path,sourceRun?&sourceRun->image:nullptr);
    if(sourceStatus<0){return sourceStatus;}
    xqtb::Image image{};
    const u32 prefix = source.size() < PAGE_SIZE ? u32(source.size()) : PAGE_SIZE;
    sourceStatus = source.read(0, source.buffer, prefix);
    if (sourceStatus != S_OK) return sourceStatus;
    if (!xqtb::validate(source.buffer, prefix, source.size(), image)) return S_INVALID;
    if(console&&!source.trusted("/boot/conhost.xqtb")){return S_DENIED;}
    [[maybe_unused]] const bool packaged = source.packaged();
#define LOADED_BOOT(path) source.trusted(path)
#define LOADED_PACKAGED packaged
    if (strlen(arguments) > 255) { return S_LIMIT; }
    int reserved = processIds.reserve();
    if (reserved < 0) { identifier_stats.processLimits++; return S_LIMIT; }
    Process* p = &processes[reserved];
    if (p->life != ProcessLife::Empty) { panic("PID slot still owned", reserved, p->pid); }
    memset((void*)p, 0, sizeof(*p));
    p->life = ProcessLife::Building;
    p->schedulingClass = console ? SchedulingClass::System : SchedulingClass::User;
    p->completion_object = (u32)(completion + 1);
    if (adopted) { *adopted = true; }
    p->reclaimScore = (i16)(policy == PROCESS_STRICT ? ReclaimClass::Background
                                                       : ReclaimClass::InteractiveBackground);
    if (console) { p->reclaimScore = (i16)ReclaimClass::Service; }
    if (!p->space.initialize()) { abortBuild(*p); return S_LIMIT; }
    p->space.pd = paging_user_create();
    const int threadStatus = p->space.pd ? reserveThread(*p, p->mainThread) : S_NOMEM;
    if (threadStatus != S_OK) { abortBuild(*p); return threadStatus; }
    RunData* run = completion >= 0 ? completions[objects[completion].value].run : 0;
    const Process* parent = run && !run->newGroup ? findProcess(run->parent) : nullptr;
    if (parent) {
      constexpr int ChildScoreOffset = 100;
      int score = parent->reclaimScore + ChildScoreOffset;
      const int maxScore = (int)ReclaimClass::Background;
      const int minScore = (int)ReclaimClass::Foreground;
      if (score > maxScore) { score = maxScore; }
      else if (score < minScore) { score = minScore; }
      p->reclaimScore = (i16)score;
    }
#ifdef PAVONIS_SHELL_BRIDGE
    // 仅按只读 /boot 节点身份和精确模式启用；可写副本、普通镜像无此能力。
    const char* probe_mode = arguments;
    if (run) {
      probe_mode = run->cli.argc == 1 ? run->cli.bytes : "";
    }
    p->testReadyMarker=nullptr;
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/pipetest.xqtb") && streq(probe_mode,"pipe-oom"))
      mmtest::arm(p->space.pd, mmtest::Stage::PipePage, 1);
    if(LOADED_BOOT("/boot/probe.xqtb")) {
      if(streq(probe_mode,"/disk-output")) p->testReadyMarker="DISK COMMIT READY\n";
      if(streq(probe_mode,"/j17-storage")) p->testReadyMarker="JOB STORAGE READY\n";
      p->stopProbe = !run && (streq(probe_mode,"/pause-mixed") || streq(probe_mode,"/pause-birth") ||
        streq(probe_mode,"/pause-time") || streq(probe_mode,"/pause-io") || streq(probe_mode,"/pause-range"));
      if(streq(probe_mode,"/pause-io")) p->testReadyMarker="PAUSE IO READY\n";
      if(streq(probe_mode,"/audit-gate")) p->testReadyMarker="AUDIT SAVE READY\n";
    }
    if(LOADED_BOOT("/boot/fstest.xqtb") && (streq(probe_mode,"c-exit")||streq(probe_mode,"c-cancel")))
      p->testReadyMarker="EXT2 C cleanup ready\n";
    if (policy==PROCESS_STRICT && LOADED_BOOT("/boot/fstest.xqtb") &&
        (streq(probe_mode,"c-stream-gate") || streq(probe_mode,"c-stream-cancel")))
      p->testReadyMarker="STREAM read ready\n";
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/probe.xqtb") &&
        (streq(probe_mode, "/stack-lazy") || streq(probe_mode, "/stack-admission") ||
         streq(probe_mode, "/stack-oom") || streq(probe_mode, "/stack-oom-hard") ||
         streq(probe_mode, "/stack-reclaim") || streq(probe_mode, "/stack-anon"))) {
      p->stackProbe = true;
      if (streq(probe_mode, "/stack-oom") || streq(probe_mode, "/stack-oom-hard")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Stack, 1, streq(probe_mode, "/stack-oom-hard"));
      }
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/imageprobe.xqtb") &&
      streq(probe_mode, "oom-image")) {
      mmtest::arm(p->space.pd, mmtest::Stage::Image, 1);
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/imageprobe.xqtb") &&
        streq(probe_mode, "oom-vma-image")) {
      mmtest::arm(p->space.pd, mmtest::Stage::Vma, 1);
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/fstest.xqtb") &&
      (streq(probe_mode, "anon-oom") || streq(probe_mode, "anon-fault-oom"))) {
      mmtest::arm(p->space.pd, mmtest::Stage::Anonymous, 1, true);
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/elf-data.xqtb")) {
      if (streq(probe_mode,"table")) mmtest::arm(p->space.pd, mmtest::Stage::Table, 0);
      for (u32 i=0;i<6;++i) {
        char mode[] = "vma0";
        mode[3] += i;
        if (streq(probe_mode,mode)) mmtest::arm(p->space.pd, mmtest::Stage::Vma, i);
        if (i>=4) continue;
        mode[0]='m'; mode[1]='a'; mode[2]='p';
        if (streq(probe_mode,mode)) mmtest::arm(p->space.pd, mmtest::Stage::Image, i);
      }
    }
#endif
    int status = loadSegment(p, source, image.code, false);
    if (status == S_OK) status = loadSegment(p, source, image.data, true);
    if (status != S_OK) { abortBuild(*p); return status; }
    phys_t params_page = allocateStartupPage(p, USER_ARGUMENTS, 0).page;
    if (!params_page) {
      abortBuild(*p);
      return S_NOMEM;
    }
    status = register_mapping(p, USER_ARGUMENTS, PAGE_SIZE, VmaType::Params, false);
    if (status != S_OK) { abortBuild(*p); return status; }
    u8* params = (u8*)kmap(params_page);
    memcpy(params, arguments, strlen(arguments) + 1);
    memset(params + 256, 0, 128); // reserved parameter area
    kunmap(params);
    status = alloc_user_stack(p, USER_MAIN_STACK_TOP, USER_MAIN_STACK_BYTES);
#ifdef PAVONIS_SHELL_BRIDGE
    if (!status && run && run->startup.info.bytes > PAGE_SIZE && LOADED_BOOT("/boot/probe.xqtb") &&
        streq(probe_mode, "/oom-startup")) mmtest::arm(p->space.pd, mmtest::Stage::Image, 1);
#endif
    if (!status && run && run->startup.info.size)
      status = mapStartup(p, run->startup, run->cli.argv_bytes);
    if (status != S_OK) {
      abortBuild(*p);
      return status;
    }
#ifdef PAVONIS_SHELL_BRIDGE
    // Stable file-output preparation tests: exact immutable system inode and strict policy.
    if (policy == PROCESS_STRICT && LOADED_PACKAGED &&
        LOADED_BOOT("/boot/fstest.xqtb")) {
      const bool anon = streq(probe_mode, "c-read-anon") || streq(probe_mode, "c-dir-anon") ||
                        streq(probe_mode,"c-stream-memory");
      const bool table = streq(probe_mode, "c-read-table") || streq(probe_mode, "c-dir-table");
      if (anon || table) { mmtest::arm(p->space.pd, anon ? mmtest::Stage::Anonymous : mmtest::Stage::Table, 0); }
    }
    const bool severalBuffers = streq(probe_mode, "wait-buffers-dir") || streq(probe_mode, "wait-buffers-run");
    // These modes need compatibility authority for the calls they exercise.
    // Their exact read-only probe selectors may inject preparation failure too.
    if ((policy == PROCESS_STRICT || severalBuffers || streq(probe_mode, "wait-completion")) && LOADED_PACKAGED &&
        LOADED_BOOT("/boot/reclaim.xqtb")) {
      const bool copy = streq(probe_mode, "copy");
      if (streq(probe_mode, "cleanup-gate") || streq(probe_mode, "cleanup-timeout")) {
        pr_debug("MM CLEANUP pd="); pr_debug_hex(virt_to_phys(p->space.pd)); pr_debug("\n");
      }
      if (streq(probe_mode, "range-rollback")) { mmtest::arm(p->space.pd, mmtest::Stage::Fragment, 1); }
      p->space.traceRange = streq(probe_mode, "mp-retry-write") || streq(probe_mode, "range-metadata") || streq(probe_mode, "range-cancel") ||
        streq(probe_mode, "range-unmap") || streq(probe_mode, "range-rollback") ||
        streq(probe_mode, "range-gate") || streq(probe_mode, "range-timeout");
      if (p->space.traceRange) { pr_debug("MM RANGE pd="); pr_debug_hex(virt_to_phys(p->space.pd)); pr_debug("\n"); }
      const bool repeat = streq(probe_mode, "fault");
      if (copy || repeat || streq(probe_mode, "protect") || streq(probe_mode, "mp-retry-read") ||
          streq(probe_mode, "pool-recovery") || streq(probe_mode, "pool-recovery-fail") ||
          streq(probe_mode, "pool-release")) {
        p->reclaimScore = (i16)ReclaimClass::Service;
      }
      // These probes use global admission as a barrier while exercising pool allocation.
      p->poolProbeProtected = streq(probe_mode, "pool-populate") || streq(probe_mode, "pool-denied");
      p->cacheAdmissionProbe = streq(probe_mode, "cache-admit") ? 1 :
          streq(probe_mode, "cache-denied") ? 2 : 0;
      if (streq(probe_mode, "budget-fair")) {
        p->reclaimScore = (i16)ReclaimClass::Service;
        mmtest::arm(p->space.pd, mmtest::Stage::HighFallback, 512, true);
      } else if (streq(probe_mode, "wait-pipe") || streq(probe_mode, "wait-retry") ||
          streq(probe_mode, "wait-timeout") || streq(probe_mode, "wait-close") ||
          streq(probe_mode, "wait-cancel") || streq(probe_mode, "wait-unmap") || streq(probe_mode, "wait-completion") ||
          streq(probe_mode, "wait-join") || streq(probe_mode, "wait-join-timeout") ||
          streq(probe_mode, "wait-peer-close") || streq(probe_mode, "wait-terminal") ||
          streq(probe_mode, "wait-terminal-hard") || severalBuffers) {
        mmtest::arm(p->space.pd, mmtest::Stage::Anonymous,
          streq(probe_mode, "wait-retry") || streq(probe_mode, "wait-timeout") || severalBuffers ? 1 : 0,
          streq(probe_mode, "wait-close") || streq(probe_mode, "wait-peer-close") ||
          streq(probe_mode, "wait-unmap") || streq(probe_mode, "wait-cancel") ||
          streq(probe_mode, "wait-terminal-hard"));
      } else if (streq(probe_mode, "wait-table")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Table, 0);
      } else if (copy || repeat || streq(probe_mode, "retry") || streq(probe_mode, "mp-retry-read") || streq(probe_mode, "mp-retry-write")) {
        mmtest::arm(p->space.pd, mmtest::Stage::ReclaimData, 0, repeat);
      } else if (streq(probe_mode, "e1-oom")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Fragment, 1);
      } else if (streq(probe_mode, "e2-oom")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Fragment, 0);
      } else if (streq(probe_mode, "table-copy") || streq(probe_mode, "table-fault") ||
                 streq(probe_mode, "table-fault-hard") || streq(probe_mode, "table-peers") ||
                 streq(probe_mode, "table-cancel")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Table, 0, streq(probe_mode, "table-fault-hard"));
      } else if (streq(probe_mode, "table-pressure")) {
        mmtest::arm(p->space.pd, mmtest::Stage::TablePressure, 0);
      } else if (streq(probe_mode, "pool-recovery") || streq(probe_mode, "pool-recovery-fail")) {
        const auto next = streq(probe_mode, "pool-recovery-fail") ? mmtest::Stage::MigrationHigh
                                                                : mmtest::Stage::HighFallback;
        mmtest::arm(p->space.pd, mmtest::Stage::HighFallback, 0, false, next);
        pr_debug("MM POOL OWNER pd=");
        pr_debug_hex(virt_to_phys(p->space.pd));
        pr_debug("\n");
      } else if (streq(probe_mode, "pool-hold-low")) {
        mmtest::arm(p->space.pd, mmtest::Stage::HighFallback, 0, false, mmtest::Stage::HighFallback);
      }
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/poltest.xqtb") &&
      (streq(arguments, "paging-c") || streq(arguments, "paging-c-oom"))) {
      int status = paging_probe_setup(p, streq(arguments, "paging-c-oom"));
      if (status != S_OK) {
        abortBuild(*p);
        return status;
      }
      check_launch_mappings(p);
    }
    if (policy == PROCESS_STRICT && LOADED_BOOT("/boot/imageprobe.xqtb")) {
      if (streq(probe_mode, "wide") || streq(probe_mode, "bss-sparse")) { check_launch_mappings(p); }
      if (streq(probe_mode, "bss-retry") || streq(probe_mode, "bss-hard")) {
        mmtest::arm(p->space.pd, mmtest::Stage::Bss, 0, streq(probe_mode, "bss-hard"));
      }
      if (streq(probe_mode, "oom-vma-guard") || streq(probe_mode, "oom-vma-stack") ||
          streq(probe_mode, "oom-stack-data") || streq(probe_mode, "oom-stack-publish")) {
        p->stackProbe = true;
        p->reclaimScore = (i16)ReclaimClass::Service;
      }
      // Each worker failure probe first creates and joins one worker to sample its address.
      if (streq(probe_mode, "oom-vma-guard")) { mmtest::arm(p->space.pd, mmtest::Stage::Vma, 2); }
      else if (streq(probe_mode, "oom-vma-stack")) { mmtest::arm(p->space.pd, mmtest::Stage::Vma, 3); }
      else if (streq(probe_mode, "oom-stack-data")) { mmtest::arm(p->space.pd, mmtest::Stage::Stack, 1); }
      else if (streq(probe_mode, "oom-stack-publish")) { mmtest::arm(p->space.pd, mmtest::Stage::ThreadPublish, 1); }
    }
#endif
#ifdef PAVONIS_SHELL_BRIDGE
    // Direct packaged probes receive one root. Only home-capable harnesses
    // may delegate writes. A program launched from data gets no such grant.
    if (!console && !run && LOADED_PACKAGED) {
      const u32 rights = caps & CAP_HOME ? FS_RIGHTS : FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE;
      int root = filesys_root_directory(p->handles, "/", rights);
      if (root < 0) { abortBuild(*p); return root; }
      p->directory = (u32)root;
    }
#endif
    if (run) {
      p->cwd = run->cwd; run->cwd = nullptr;
      if (run->pending_directory) {
        int h = handle_open(p->handles, (int)run->pending_directory - 1, run->directory_rights);
        if (h < 0) { abortBuild(*p); return h; }
        p->directory = (u32)h;
        run->pending_directory = 0; /* Transfer the pending reference to the child. */
      }
      u32* handles[3] = {&run->cli.in, &run->cli.out, &run->cli.err};
      for (int i = 0; i < 3; i++) {
        int rc = run->streams[i].install(p->handles, i, *handles[i]);
        if (rc < 0) { abortBuild(*p); return rc; }
      }
    }
#if PAVONIS_REMOTE
    status = source.pinInstalled(p->installedImage);
    if (status != S_OK) { abortBuild(*p); return status; }
#endif
    status = source.unchanged();
    if (status != S_OK) { abortBuild(*p); return status; }
    // Loading the executable can sleep. Revalidate the caller's output before
    // binding the terminal, after the last potentially blocking allocation.
    if (run && run->pidOutput) {
      int ready = uaccess_prepare(current->space.pd, run->pidOutput, sizeof(u32), UserAccess::WRITE);
      if (ready != S_OK) { abortBuild(*p); return ready; }
    }
    // A descendant loading from disk can lose its group while asleep, even
    // with all three streams detached from the terminal.
    if (parent && parent->life != ProcessLife::Live) { abortBuild(*p); return S_CLOSED; }
    if (run && (run->session || run->childTerminal)) {
      const u32 prospective = ((processIds.slots[reserved].generation.value + 1) << 7) | (reserved + 1);
      const u32 group=run->joinGroup ? run->joinGroup : parent ? parent->group_id : prospective;
      int bound = terminal_bind_interactive(run->session ? run->session : run->childTerminal, p->handles, prospective,
        group, &run->cli, run->session != nullptr, run->session && !(PAVONIS_REMOTE && run->cli.in) ? 7u : run->terminalRoles, run->directJob);
      if (bound < 0) { abortBuild(*p); return bound; }
      if (run->session) { p->consoleCompletion = terminal::controlIdentity(run->session); }
      if (run->session || terminal::isForeground(run->childTerminal, group)) {
        p->reclaimScore = (i16)ReclaimClass::Foreground;
      }
    }
    if (run && run->startup.info.size) {
      auto& d = run->startup.info;
      d.in = run->cli.in; d.out = run->cli.out; d.err = run->cli.err;
      auto* target = static_cast<u8*>(kmap(params_page));
      memcpy(target + STARTUP_INFO_OFFSET, &d, sizeof(d));
      kunmap(target);
    }
    // 提交之后不再执行会失败的资源分配；完整 PID 先绑定完成记录，再进入就绪队列。
    p->pid = processIds.commit((u32)reserved);
    if (!p->pid) { panic("PID commit state", reserved, 0); }
    childQueueCreated(reserved, p->pid);
    p->group_id = run && run->joinGroup ? run->joinGroup : parent ? parent->group_id : p->pid;
    p->parentPid = run ? run->parent : 0;
    p->sessionId = run ? run->sessionId : 0;
    p->sessionManager = run ? run->manager : 0;
    // Recheck after loading, which can sleep while the group is stopped.
#ifdef PAVONIS_SHELL_BRIDGE
    if (parent && parent->stopOnPublish) {
      current->stopOnPublish = false;
      setGroupStopped(parent->sessionId, parent->group_id, true);
    }
#endif
    p->jobStopped = parent && parent->jobStopped;
    if (run && run->directJob) {
      p->jobStopped = true;
      if (run->joinGroup) {
        terminal::abortJob(run->childTerminal); // drop only the temporary reservation
      } else {
        completions[objects[completion].value].leader = true;
        terminal::commitJob(run->childTerminal, p->pid, p->completion_object);
      }
    }
    terminal::processStarted(p->sessionId, p->group_id);
    p->startedTick = ticks;
    RtcDateTime started{}; rtc_read(&started);
    p->started = {sizeof(CalendarTime), 1, started.year, started.month, started.day, started.hour, started.minute, started.second};
    identifier_stats.processes++;
    p->completion_object = (u32)(completion + 1);
    if (completion >= 0) {
      completions[objects[completion].value].result.pid = p->pid;
      completions[objects[completion].value].parent = p->parentPid;
    }
    p->policy = policy;
    p->workspace_frontend = console;
    p->life = ProcessLife::Live;
    p->caps = caps & (CAP_HOME | CAP_MANAGE);
    u32 j = 0;
    const char* imageName=path;for(const char* at=path;*at;++at){if(*at=='/'){imageName=at+1;}}
    while (imageName[j] && j < 31) {
      p->name[j] = imageName[j];
      j++;
    }
    p->codeEnd = image.code.address + image.code.fileBytes;
    p->mainThread->stackBytes = USER_MAIN_STACK_BYTES;
    p->mainThread->initialize(image.entry, USER_MAIN_STACK_TOP);
#ifdef PAVONIS_SHELL_BRIDGE
    p->mainThread->overflowProbe = !run && LOADED_PACKAGED && LOADED_BOOT("/boot/probe.xqtb") &&
      streq(arguments, "/kernel-stack-overflow");
    p->mainThread->irqProbe = !run && LOADED_PACKAGED && LOADED_BOOT("/boot/probe.xqtb") && streq(arguments, "/schedule-irq");
#endif
    if (run && run->timed) {
      armTimer(p->timer, run->deadline, TimerKind::Run, p);
    }
    pr_debug("PROCESS start ");
    pr_debug(p->name);
    pr_debug(" pid=");
    pr_debug_hex(p->pid);
    pr_debug(" reclaim=");
    pr_debug_hex((u32)(i32)p->reclaimScore);
    pr_debug("\n");
    if (console) { pr_debug("PROCESS trusted scheduling class="); pr_debug_hex((u32)p->schedulingClass); pr_debug("\n"); }
    {
      pr_debug("PROCESS group pid=");
      pr_debug_hex(p->pid);
      pr_debug(" id=");
      pr_debug_hex(p->group_id);
#if PAVONIS_RAM_ONLY && PAVONIS_SERIAL_LOG
      // Sample in thread context. No logging from the timer or keyboard IRQ.
      pr_debug(" ticks=");
      pr_debug_hex(ticks);
      pr_debug(" irq1=");
      pr_debug_hex(keyboard_irqs);
#endif
      pr_debug("\n");
    }
    return (int)p->pid;
  }

#undef LOADED_BOOT
#undef LOADED_PACKAGED
  int launchConsole(void) {
    return launch_policy("/boot/conhost.xqtb", 0, "", PROCESS_COMPAT, -1, true);
  }
  static int tracked_launch(HandleTable& owner, const char* path, const char* args, RunData* run) {
    int slot;
    for (slot = 0; slot < PROCESS_COMPLETIONS && completions[slot].used; slot++){
      ;
    }
    if (slot == PROCESS_COMPLETIONS) { run_free(run); return S_LIMIT; }
    completions[slot].used = 1;
    completions[slot].run = run;
    int object = object_new(ObjType::PROCESS, slot);
    if (object < 0) { completionRelease(slot); return object; }
    int handle = handle_reserve(owner, object, PROCESS_WAIT);
    if (handle < 0) { object_unref(object); return handle; }
    objects[object].refs++;
    bool adopted = false;
    int pid = launch_policy(path, 0, args, PROCESS_STRICT, object, false, &adopted);
    if (pid < 0) {
      handle_cancel(owner, (u32)handle);
      if (!adopted) { object_unref(object); }
      return pid;
    }
    handle_publish(owner, (u32)handle);
    return handle;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  void runLimits(RunLimits* out) {
    *out = (RunLimits){
      sizeof(RunLimits), 2, HANDLES < PIPE_COUNT/3 ? HANDLES : PIPE_COUNT/3,
      RUN_ARGC, RUN_ARGS, RUN_PIPE_BYTES, RUN_IO_MAX, RUN_TIMEOUT_MAX};
  }
  // Use the launch worker's private table only for constructing the pair.
  // The completion owns the read end. The pending end transfers at launch.
  static int bindRunPipe(HandleTable& owner,RunData& run,u32 role,const RunSpec& spec) {
    PipePair pair{};
    int rc=pipe_create(owner,RUN_PIPE_BYTES,&pair);
    if (rc<0) return rc;
    int reader=pipe_acquire(owner,pair.read,0);
    if (reader<0) rc=reader;
    else {
      run.readers[role]=reader+1;
      rc = run.streams[role].acquire(owner, role ? pair.write : pair.read, role);
      if (!rc && !role && spec.input_bytes) {
        Object* writer=handle_get(owner,pair.write,ObjType::PIPE_WRITE,2);
        int n=pipe_transfer(writer,0,(void*)spec.input,spec.input_bytes);
        if (n!=(int)spec.input_bytes) rc=n<0 ? n : S_IO;
      }
    }
    handle_close(owner,pair.read);
    handle_close(owner,pair.write); // stdin now ends at the supplied prefix
    return rc;
  }
  int runStart(HandleTable& owner, const RunSpec* spec, u32 directory, u32 rights) {
    if (spec->size != sizeof(RunSpec) || spec->version != 1 || spec->flags ||
      spec->reserved || spec->argc > RUN_ARGC || spec->argv_bytes > RUN_ARGS ||
      spec->input_bytes > RUN_PIPE_BYTES || spec->timeout_ticks > RUN_TIMEOUT_MAX ||
      (!spec->argc && spec->argv_bytes)) {
      return S_INVALID;
    }
    if ((!directory && rights) || (directory && !rights)) {
      return S_INVALID;
    }
    RunData* run = (RunData*)kpage_alloc();
    if (!run) {
      return S_NOMEM;
    }
    /* Caller has bounded and validated these kernel/user input ranges. */
    const char* path = (const char*)spec->path;
    u32 path_size = 0;
    while (path_size < sizeof(run->path) && path[path_size]) {
      path_size++;
    }
    if (path_size == sizeof(run->path) || path[0] != '/') { run_free(run); return S_INVALID; }
    memcpy(run->path, path, path_size + 1);
    run->cli.size = sizeof(CliInfo); run->cli.version = CLI_INFO_VERSION;
    run->cli.argc = spec->argc; run->cli.argv_bytes = spec->argv_bytes;
    if (spec->argc) {
      memcpy(run->cli.offsets, (void*)spec->offsets, spec->argc * 4);
    }
    if (spec->argv_bytes) {
      memcpy(run->cli.bytes, (void*)spec->argv, spec->argv_bytes);
    }
    u32 next = 0;
    for (u32 i = 0; i < spec->argc; i++) {
      if (run->cli.offsets[i] != next || next >= spec->argv_bytes) { run_free(run); return S_INVALID; }
      while (next < spec->argv_bytes && run->cli.bytes[next]) {
        next++;
      }
      if (next == spec->argv_bytes) { run_free(run); return S_INVALID; }
      next++;
    }
    if (next != spec->argv_bytes) { run_free(run); return S_INVALID; }
    run->inputBytes=spec->input_bytes;
    for (u32 i=0;i<3;++i) {
      int rc=bindRunPipe(owner,*run,i,*spec);
      if (rc<0) { run_free(run); return rc; }
    }
    run->timed = spec->timeout_ticks != 0;
    run->deadline = ticks + spec->timeout_ticks;
    if (directory) {
      int object = filesys_acquire_directory(owner, directory, rights);
      if (object < 0) { run_free(run); return object; }
      run->pending_directory = (u32)object + 1;
      run->directory_rights = rights;
      int status = filesys_pin_root(object, rights, run->cwd);
      if (status < 0) { run_free(run); return status; }
    }
    return tracked_launch(owner, run->path, "", run);
  }
  bool testStopGroup(u32 pid, bool stop) {
    auto* p = findProcess(pid);
    if (!p || !p->stopProbe || p->life != ProcessLife::Live || p->group_id != pid || p->jobStopped == stop) return false;
    setGroupStopped(p->sessionId, pid, stop);
    return true;
  }
  bool testCleanupHold(u32 pid) {
    if (!pid) { return vfs::reclaim_test_hold(nullptr) == vfs::Status::Ok; }
    Process* p = findProcess(pid);
    if (!p || p->life != ProcessLife::Live || !streq(p->name, "reclaim.xqtb")) { return false; }
    return vfs::reclaim_test_hold(&p->cleanup.objects) == vfs::Status::Ok;
  }
  bool testProtectReclaimHarness(u32 pid) {
    Process* p = findProcess(pid);
    if (!p || p->life != ProcessLife::Live || p->policy != PROCESS_COMPAT ||
        !streq(p->name, "brokerqa.xqtb") || p->sessionId) { return false; }
    p->reclaimHarness = true; return true;
  }
#endif
  static bool validArguments(const CliInfo& cli) {
    u32 next = 0;
    if (cli.argc > RUN_ARGC || cli.argv_bytes > RUN_ARGS) { return false; }
    for (u32 i = 0; i < cli.argc; ++i) {
      if (cli.offsets[i] != next || next >= cli.argv_bytes) { return false; }
      while (next < cli.argv_bytes && cli.bytes[next]) { ++next; }
      if (next == cli.argv_bytes) { return false; }
      ++next;
    }
    return next == cli.argv_bytes;
  }
  static void information(const Process&, ProcessInfoV2&, bool);
  static int createProcess(ProcessCreateSpec& spec, const char* relative, u32& pid, u32 output) {
    if (spec.version != 1 || spec.policy != PROCESS_STRICT) return S_INVALID;
    if (spec.startup_flags & INHERIT_FS) {
      if (!current->cwd) { return S_NOTFOUND; }
      // Use the original cookies, never a recycled slot or a caller-selected directory.
      spec.directory = current->directory;
      if (!handle_get(current->handles, spec.directory, ObjType::DIRECTORY, FS_DELEGATE)) { return S_BADHANDLE; }
      spec.directory_rights = current->handles.rights(spec.directory);
    }
    auto* data = static_cast<RunData*>(kpage_alloc());
    if (!data) { return S_NOMEM; }
    int status = S_OK;
    data->cli.size = sizeof(CliInfo); data->cli.version = CLI_INFO_VERSION;
    data->pidOutput = output;
    if (spec.startup_flags & STARTUP_VECTOR) {
      status = snapshot(data->startup, data->cli, spec);
      if (status) { run_free(data); return status; }
    } else {
      data->cli.argc = spec.argc; data->cli.argv_bytes = spec.argv_bytes;
      if (spec.argc) { memcpy(data->cli.offsets, (const void*)spec.offsets, spec.argc * 4); }
      if (spec.argv_bytes) { memcpy(data->cli.bytes, (const void*)spec.argv, spec.argv_bytes); }
    }
    void* reservation = nullptr;
    if (spec.job) {
      data->joinGroup = spec.job == PROCESS_NEW_JOB ? 0 : spec.job;
      status = terminal::reserveJob(current->sessionId, current->pid, data->joinGroup, reservation);
      data->childTerminal = reservation;
      data->directJob = true;
    }
    data->parent = current->pid; data->sessionId = current->sessionId; data->manager = current->sessionManager;
    if (!status && spec.control) {
      status = terminal::prepareCreate(current->handles, current->pid, spec,
        data->session, data->sessionId, data->manager);
    }
    if (!status && (!spec.directory != !spec.directory_rights)) { status = S_INVALID; }
    if (!status && !data->startup.info.size && !validArguments(data->cli)) { status = S_INVALID; }
    if (!status && spec.directory) {
      int grant = filesys_acquire_directory(current->handles, spec.directory, spec.directory_rights);
      if (grant < 0) { status = grant; } else { data->pending_directory = grant + 1; data->directory_rights = spec.directory_rights; }
    }
    if (!status && (spec.startup_flags & INHERIT_FS)) {
      data->cwd = vfs::share_cwd(current->cwd);
    } else if (!status && (spec.directory_rights & FS_LOOKUP)) {
      status = filesys_pin_root(data->pending_directory - 1, data->directory_rights, data->cwd);
    }
    if (!status) {
      const bool at_cwd = spec.image_directory == FS_AT_CWD;
      if (at_cwd && !current->cwd) status = S_BADHANDLE;
      else status = filesys_image_node(current->handles, at_cwd ? current->directory : spec.image_directory,
                                      relative, data->image, at_cwd ? current->cwd : nullptr);
      u32 n=0;while(relative[n]&&n<sizeof(data->path)-1){data->path[n]=relative[n];++n;}data->path[n]=0;
    }
    if (!status && !spec.control) {
      status = terminal::prepareChild(current->handles, spec, current->sessionId, current->group_id,
        data->childTerminal, data->terminalRoles);
    }
    const u32 streams[] = {spec.in, spec.out, spec.err};
    for (u32 i = 0; !status && i < 3; ++i) {
      #if PAVONIS_REMOTE
      if (spec.control && streams[i] && !(current->workspace_frontend && spec.in && spec.out && spec.err)) { status = S_INVALID; }
#else
      if (spec.control && streams[i]) { status = S_INVALID; }
#endif
      else if (streams[i] && !(data->terminalRoles & (1u << i))) {
        status = data->streams[i].acquire(current->handles, streams[i], i);
      }
    }
    void* session = data->session;
    if (status) { run_free(data); }
    else {
      data->newGroup = spec.control || spec.job;
      status = tracked_launch(current->handles, data->path, data->cli.argc == 1 && data->cli.argv_bytes <= 256 ? data->cli.bytes : "", data);
      if (status >= 0) {
        Object* object = handle_get(current->handles, status, ObjType::PROCESS, PROCESS_WAIT);
        pid = completions[object->value].result.pid;
      }
    }
    if (reservation && status < 0) { terminal::abortJob(reservation); }
    if (session && status >= 0) { terminal::created(session, pid); }
    return status;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  static int run_result(const Object* object, RunResult* out) {
    int slot = object->value;
    RunData* run = completions[slot].run;
    if (!run) {
      return S_INVALID;
    }
    if (!completions[slot].complete) {
      return S_AGAIN;
    }
    const auto& result=completions[slot].result;
    *out = {result,run->inputBytes,result.reason!=PROCESS_EXITED,
            run->drained[0]+run->tail[0],run->drained[1]+run->tail[1]};
    return 0;
  }
  int runResult(HandleTable& owner, u32 handle, RunResult* out) {
    Object* object = handle_get(owner, handle, ObjType::PROCESS, PROCESS_WAIT);
    return object ? run_result(object, out) : S_BADHANDLE;
  }
  int runRead(HandleTable& owner,u32 handle,u32 role,void* out,u32 cap) {
    if (role<1 || role>2 || cap>RUN_PIPE_BYTES) return S_INVALID;
    Object* o=handle_get(owner,handle,ObjType::PROCESS,PROCESS_WAIT);
    if (!o) return S_BADHANDLE;
    auto& c=completions[o->value];
    RunData* run=c.run;
    if (!run || !run->readers[role]) return S_INVALID;
    u32& tail=run->tail[role-1];
    if (c.complete && cap>tail) cap=tail;
    Object* reader=&objects[run->readers[role]-1];
    int n=pipe_transfer(reader,1,out,cap);
    if (n>0) {
      if (c.complete) tail-=n;
      run->drained[role-1]+=n;
      pipeWake(reader);
    }
    return n==S_AGAIN ? 0 : n;
  }
  int cancelOwned(HandleTable& owner, u32 handle) {
    Object* object = handle_get(owner, handle, ObjType::PROCESS, PROCESS_WAIT);
    if (!object) {
      return S_BADHANDLE;
    }
    if (completions[object->value].complete) {
      return 0;
    }
    Process* process = completionProcess(*object);
    if (!process) {
      return S_NOTFOUND;
    }
    process->retire(PROCESS_CANCELED, 0);
    return S_OK;
  }
#endif
  void terminalForeground(u32 pid, bool foreground) {
    for (auto& process : processes) {
    Process* p = &process;
    if (!p->pid || p->group_id != pid || p->life != ProcessLife::Live || !p->sessionId) { continue; }
    const i16 priority = (i16)(foreground ? ReclaimClass::Foreground
                                          : ReclaimClass::InteractiveBackground);
    if (p->reclaimScore != priority) {
      p->reclaimScore = priority;
      pr_debug("PROCESS foreground ");
      pr_debug(p->name);
      pr_debug(" pid=");
      pr_debug_hex(p->pid);
      pr_debug(" reclaim=");
      pr_debug_hex((u32)(i32)priority);
      pr_debug("\n");
    }
    }
  }
#ifdef PAVONIS_SHELL_BRIDGE
  int kill(u32 pid) {
    Process* p = findProcess(pid);
    if (!p) { return S_NOTFOUND; }
    p->retire(PROCESS_KILLED, 0);
    return S_OK; // First terminal event wins, including pending reaping.
  }
#endif
  void leave() {
    Thread* t = threads[currentThread];
    t->switchRequested = true;
  }
  static Object* pipe_handle(u32 handle, int reading) {
    return handle_get(current->handles, handle, reading ? ObjType::PIPE_READ : ObjType::PIPE_WRITE,
      reading ? 1 : 2);
  }
  static int transfer_pipe(u32 handle, int reading, u32 buffer, u32 bytes) {
    if (bytes > STREAM_IO_MAX) {
      return S_INVALID;
    }
    if (bytes) {
      UACCESS_TRY(uaccess_prepare(current->space.pd, buffer, bytes, reading ? UserAccess::WRITE : UserAccess::READ));
    }
    Object* endpoint = pipe_handle(handle, reading);
    if (!endpoint) { return S_BADHANDLE; }
    if (!reading && bytes && !threads[currentThread]->waitNotified) {
      const u32 reader = pipe_peer(endpoint);
      if (reader && pipeWritersQueued(reader)) return S_AGAIN;
    }
    int result = pipe_transfer(endpoint, reading, (void*)buffer, bytes);
    if (result > 0) {
      pipeWake(endpoint);
      u32 peer = pipe_peer(endpoint);
      if (peer) { pipeWake(&objects[peer - 1]); }
    }
    return result;
  }
  bool jobPending() {
    for (u32 i = current->handles.nextSlot(0); i < HANDLES; i = current->handles.nextSlot(i + 1)) {
      const u32 handle = current->handles.tokenAt(i);
      const Object* o = handle_get(current->handles, handle, ObjType::PROCESS, PROCESS_WAIT);
      if (!o) continue;
      const auto& c = completions[o->value];
      if (c.parent == current->pid && c.leader && !c.jobReported &&
          (c.jobComplete || c.stopDetail)) return true;
    }
    return false;
  }
  static bool blockingResult(u32 selector) {
    return selector == RESULT_BLOCK_FLAG || selector == (RESULT_BLOCK_FLAG | RESULT_JOB_FLAG);
  }
  static int user_completion_result(Frame* f, const Object* object) {
    const bool blocking = blockingResult(f->edx);
    const bool poll = !f->ebx && f->edx == RESULT_JOB_FLAG;
    const bool any = poll || (blocking && !f->ebx);
    const bool job = poll || f->edx == (RESULT_BLOCK_FLAG | RESULT_JOB_FLAG);
    if (!any && !object) return S_BADHANDLE;
    const u32 bytes = sizeof(ProcessCompletion);
    if (blocking ? f->esi > STREAM_WAIT_MAX : (!poll && f->edx < bytes)) return S_INVALID;
    // Preparing the output can sleep. Select and consume only afterwards.
    UACCESS_TRY(uaccess_prepare(current->space.pd, f->ecx, bytes, UserAccess::WRITE));
    int pending = S_NOTFOUND;
    for (u32 i = any ? current->handles.nextSlot(0) : 0; i < HANDLES;
         i = any ? current->handles.nextSlot(i + 1) : HANDLES) {
      const u32 handle = any ? current->handles.tokenAt(i) : f->ebx;
      object = handle_get(current->handles, handle, ObjType::PROCESS, PROCESS_WAIT);
      if (!object) { if (any) continue; return S_BADHANDLE; }
      auto& c = completions[object->value];
      if (job && !c.leader) { if (any) continue; return S_INVALID; }
      bool& reported = job ? c.jobReported : c.processReported;
      if (any && (c.parent != current->pid || reported)) continue;
      if (job ? c.jobComplete : c.complete) {
        ProcessCompletion result = c.result;
        if (job && c.inputCanceled) result.detail |= JOB_INPUT_CANCELED;
        memcpy((void*)f->ecx, &result, bytes);
        if (blocking || poll) reported = true;
        return S_OK;
      }
      if (job && c.stopDetail) {
        ProcessCompletion stopped{sizeof(ProcessCompletion),2,c.result.pid,PROCESS_STOPPED};
        stopped.detail = c.stopDetail;
        memcpy((void*)f->ecx, &stopped, bytes);
        c.stopDetail = 0;
        return S_OK;
      }
      pending = S_AGAIN;
    }
    return pending;
  }
  static bool threadCode(u32 address) {
    if (address < USER_BASE || address >= current->codeEnd) { return false; }
    const VmaNode* node = mm::vma_find(current->space.vma_root, address / PAGE_SIZE);
    return node && node->type == VmaType::Image && node->hasFlag(VmaNode::Flag::Execute) &&
           paging_user_flags(current->space.pd, address) == (PAGE_PRESENT | PAGE_USER);
  }
  static Thread* threadTarget(u32 tid) {
    Thread* t = lookupThread(tid);
    return t && t->process == current && t->state != ThreadState::UNUSED ? t : nullptr;
  }
  static int createThread(u32 address, u32 bytes, u32 reserved) {
    if (bytes != sizeof(ThreadCreateSpec) || reserved) { return S_INVALID; }
    ThreadCreateSpec spec;
    u32 stackBytes;
#ifdef PAVONIS_SHELL_BRIDGE
    admissionProbe(*current);
#endif
    for (;;) {
      UACCESS_TRY(copy_from_user(current->space.pd, &spec, address, sizeof(spec)));
      if (spec.size != sizeof(spec) || spec.version != 2 || spec.flags > 1 ||
          !threadCode(spec.entry) || !threadCode(spec.trampoline)) { return S_INVALID; }
      stackBytes = spec.stackBytes ? spec.stackBytes : UserStackBytes;
      if (stackBytes < PAGE_SIZE || stackBytes > 1024u * 1024 || (stackBytes & (PAGE_SIZE - 1))) { return S_INVALID; }
      if (!backgroundPressure(*current)) { break; }
      const int admission = reclaimForAdmission(*current);
#ifdef PAVONIS_SHELL_BRIDGE
      if (current->cacheAdmissionProbe) { mmtest::restoreWatermarks(current->space.pd); }
#endif
      if (admission != S_OK) { return admission; }
    }
    Thread* t;
    int result = reserveThread(*current, t);
    if (result != S_OK) { return result; }
    u32 guardPage;
    const u32 pages = (stackBytes + UserStackGuardBytes) / PAGE_SIZE;
    if (!current->space.findAnonymous(pages, guardPage)) { releaseThread(*t); return S_LIMIT; }
    const u32 top = (guardPage + pages) * PAGE_SIZE;
    result = alloc_user_stack(current, top, stackBytes);
    if (result != S_OK) { releaseThread(*t); return result; }
    const u32 initial[] = {0, spec.entry, spec.argument};
    result = copy_to_user(current->space.pd, top - sizeof(initial), initial, sizeof(initial));
#ifdef PAVONIS_SHELL_BRIDGE
    // Last prepublication failure: no identity or join Object is consumed.
    if (result == S_OK && mmtest::fail(current->space.pd, mmtest::Stage::ThreadPublish)) { result = S_LIMIT; }
#endif
    if (result != S_OK) {
      release_user_stack(current, top, stackBytes); releaseThread(*t); return result;
    }
    t->stackBytes = stackBytes;
    t->initialize(spec.trampoline, top, sizeof(initial),
                  spec.flags == (u32)ThreadCreateFlags::Joinable);
    return (int)t->tid;
  }
  int joinResult(Thread& caller, Frame& f) {
    const bool blocking = f.edx == THREAD_JOIN_BLOCK_FLAG;
    if (blocking ? f.esi > STREAM_WAIT_MAX : f.edx < sizeof(ThreadResult)) { return S_INVALID; }
    Thread* target = threadTarget(f.ebx);
    if (!target) { return S_BADHANDLE; }
    if (target == &caller || !target->joinable) { return S_INVALID; }
    if (target->joiner && target->joiner != &caller) { return S_BUSY; }
    if (blocking) {
      target->joiner = &caller;
      caller.joinTarget = target;
    }
    UACCESS_TRY(uaccess_prepare(current->space.pd, f.ecx, sizeof(ThreadResult), UserAccess::WRITE));
    target = threadTarget(f.ebx);
    if (!target || !target->joinable) { return S_BADHANDLE; }
    if (target->joiner && target->joiner != &caller) { return S_BUSY; }
    if (target->state != ThreadState::EXITED) { return S_AGAIN; }
    ThreadResult result{sizeof(result), 1, target->tid, target->exitCode};
    UACCESS_TRY(copy_to_user(current->space.pd, f.ecx, &result, sizeof(result)));
    // 结果完整写入后才消费记录；通知或超时都不会提前领取结果。
    caller.releaseJoinClaim();
    target->dropJoinRecord();
    forgetMemoryWait(caller);
    releaseThread(*target);
    return S_OK;
  }
  static int detachThread(u32 tid, u32 reserved1, u32 reserved2) {
    if (reserved1 || reserved2) { return S_INVALID; }
    Thread* t = threadTarget(tid);
    if (!t) { return S_BADHANDLE; }
    if (!t->joinable) { return S_INVALID; }
    if (t->joiner) { return S_BUSY; }
    t->dropJoinRecord();
    if (t->state == ThreadState::EXITED) {
      releaseThread(*t);
    }
    return S_OK;
  }
  static void exitThread(int code) {
    Thread& t = *threads[currentThread];
    t.cancel();
    release_user_stack(current, t.stackTop, t.stackBytes ? t.stackBytes : UserStackBytes);
    t.stackTop = 0;
    t.exitCode = code;
    if (t.joinable) {
      t.state = ThreadState::EXITED;
      notify(t.index + 1, WaitReason::JOIN, true);
    }
    bool live = false;
    for (const auto& thread : current->thread) {
      if (thread.state != ThreadState::UNUSED && thread.state != ThreadState::EXITED) { live = true; }
    }
    if (!live) { current->retire(PROCESS_EXITED, code); }
    leave();
  }
  static bool isTerminalWait(WaitReason reason) {
    return reason == WaitReason::TERM_READ || reason == WaitReason::TERM_INPUT ||
           reason == WaitReason::TERM_WRITE || reason == WaitReason::TERM_EDIT_ACK;
  }
  static bool waitNeeded(int result) {
    const auto failure = threads[currentThread]->memory.failure;
    return result == S_AGAIN || (result == S_NOMEM &&
      (failure == UserPageStatus::DataNoMemory || failure == UserPageStatus::TableNoMemory));
  }
  static int waitRegistered(Frame* frame, int result) {
    Thread& thread = *threads[currentThread];
    if (result == S_NOMEM) {
      const auto request = thread.memory;
      const auto status = recoverUserPage(request.page, request.write, request.failure);
      if (thread.waitOp == WaitReason::NONE || current->life != ProcessLife::Live) { return thread.waitResult; }
      if (status != UserPageStatus::Ok) { thread.finishWait(status == UserPageStatus::Invalid ? S_INVALID : S_NOMEM); return thread.waitResult; }
      if (waitCondition(&thread, frame)) { return thread.waitResult; }
    }
    for (;;) {
      if (suspendCurrent() == SleepResult::Terminated) { return S_CLOSED; }
      if (thread.waitOp == WaitReason::NONE) { return thread.waitResult; }
      if (waitCondition(&thread, frame)) { return thread.waitResult; }
    }
  }

#ifdef PAVONIS_SHELL_BRIDGE
  extern "C" { u32 pipe_read_blocks, pipe_write_blocks; }
#endif
  static int blockWait(Frame* frame, u32 object, WaitReason reason, u32 timeout, int result, u32 handle = 0) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (result==S_AGAIN && reason==WaitReason::PIPE_READ) ++pipe_read_blocks;
    if (result==S_AGAIN && reason==WaitReason::PIPE_WRITE) ++pipe_write_blocks;
#endif
    threads[currentThread]->block(object, reason, timeout, handle);
    return waitRegistered(frame, result);
  }
  static int blockTerminal(Frame* frame, const Object* client, const TerminalRequest& request,
                            WaitReason reason, u32 timeout, int result) {
    Thread& thread = *threads[currentThread];
    thread.waitTerminal = request;
    return blockWait(frame, (u32)(client - objects) + 1, reason, timeout, result, request.handle);
  }
  static bool validConsoleWait(const ConsoleWaitRequest& request) {
    const u32 interests = request.interests;
    if (!interests || (interests & ~CONSOLE_INTERESTS) ||
        ((interests & CONSOLE_KEY) && (interests & CONSOLE_INPUT_RETRY)) ||
        !request.shell || request.reserved) {
      return false;
    }
    if (!(interests & CONSOLE_INPUT_RETRY)) {
      return !request.input_type && !request.input_value;
    }
    switch (request.input_type) {
      case TERM_TEXT: return request.input_value <= 255;
      case TERM_KEY: return request.input_value != 0;
      case TERM_RESIZE: return terminal_dimensions(request.input_value>>16,request.input_value&65535);
      case TERM_EOF:
      case TERM_CANCEL: return !request.input_value;
      default: return false;
    }
  }
  static int consoleWaitReady(const Object& control, const ConsoleWaitRequest& request) {
    const Object* root = handle_get(current->handles, request.shell, ObjType::PROCESS, PROCESS_WAIT);
    if (!root) {
      return S_BADHANDLE;
    }
    const auto& shell = completions[root->value];
    u32 completed = shell.complete ? (u32)CONSOLE_SHELL_DONE : 0u;
    return terminal::consoleReady(control, request, shell.result.pid, completed);
  }
  int waitCondition(Thread* t, Frame* f) {
    for (;;) {
      if (awaitUserAccess() != S_OK || t->waitOp == WaitReason::NONE) { return 1; }
      u32 now = ticks;
      int result = S_TIMEOUT;
      // 超时裁决的重审见 expireTimers() 中的 TODO；当前仍保持到期优先。
      if (!t->waitExpired(now)) {
        if (t->waitOp == WaitReason::COMPLETION || t->waitOp == WaitReason::ANY_CHILD) {
          Object* object = handle_get(current->handles, f->ebx, ObjType::PROCESS, PROCESS_WAIT);
          result = user_completion_result(f, object);
        } else if (t->waitOp == WaitReason::JOIN) {
          result = joinResult(*t, *f);
        } else if (t->waitOp == WaitReason::EVENT) {
          Object* event = handle_get(current->handles, f->ebx, ObjType::EVENT, 1);
          result = !event ? S_BADHANDLE : event->value ? S_OK : S_AGAIN;
        } else if (t->waitOp == WaitReason::CONSOLE) {
          sync::IrqGuard guard;
          const auto& request = t->waitConsole;
          const Object* control = handle_get(current->handles, request.control, ObjType::TERM_CONTROL, 1);
          if (!current->workspace_frontend) {
            result = S_DENIED;
          } else if (!control || (u32)(control - objects) + 1 != t->waitObject ||
                     control->generation != t->waitGeneration) {
            result = S_CLOSED;
          } else {
            result = consoleWaitReady(*control, request);
          }
          if (result == S_AGAIN) { t->reblock(); return 0; }
          t->finishWait(result); return 1;
        } else {
          if (isTerminalWait(t->waitOp)) {
            TerminalRequest query{TERM_READY, t->waitTerminal.handle, 0, 0, 0, 0};
            const int ready = t->memory.recheck &&
              (t->waitOp == WaitReason::TERM_READ || t->waitOp == WaitReason::TERM_WRITE)
              ? terminal_call(current->handles, current->pid, current->policy, &query, current->space.pd) : 0;
            // A terminal condition requiring no transfer needs no output page.
            result = ready >= 0 && (ready & STREAM_HANGUP) &&
              (t->waitOp == WaitReason::TERM_WRITE || !(ready & STREAM_READABLE)) ? S_CLOSED :
              terminal_call(current->handles, current->pid, current->policy, &t->waitTerminal, current->space.pd, true);
          } else {
            int reading = t->waitOp == WaitReason::PIPE_READ;
            Object* endpoint = pipe_handle(f->ebx, reading);
            const int ready = endpoint && t->memory.recheck ? pipe_ready(endpoint) : 0;
            result = !endpoint ? S_BADHANDLE : reading && (ready & STREAM_EOF) ? 0 :
              !reading && (ready & STREAM_HANGUP) ? S_CLOSED :
              transfer_pipe(f->ebx, reading, f->ecx, f->edx & ~STREAM_BLOCK_FLAG);
          }
        }
      }
      if (result == S_NOMEM) {
        const auto request = t->memory;
        const auto status = recoverUserPage(request.page, request.write, request.failure);
        if (t->waitOp == WaitReason::NONE || current->life != ProcessLife::Live) { return 1; }
        if (status == UserPageStatus::Ok) { continue; }
        result = status == UserPageStatus::Invalid ? S_INVALID : S_NOMEM;
      }
      if (t->waitOp == WaitReason::NONE || current->life != ProcessLife::Live) { return 1; }
      if (result == S_AGAIN) {
        /* Another waiter may have transferred first. Keep the original deadline. */
        t->reblock();
        return 0;
      }
      t->finishWait(result);
      return 1;
    }
  }
  /* Allow local mechanisms, public queries and explicitly authorized objects.
  * New calls are denied until reviewed; old ambient paths cannot bypass this. */
  static int strict_call(u32 call) {
    switch (call) {
    case SYS_EXIT: case SYS_YIELD: case SYS_KLOG_READ: case SYS_LOG: case SYS_TICKS:
    case SYS_CLOSE: case SYS_DUP:
    case SYS_THREAD_CREATE: case SYS_THREAD_JOIN: case SYS_THREAD_DETACH: case SYS_THREAD_EXIT_CODE:
    case SYS_EVENT_CREATE: case SYS_EVENT_SET: case SYS_EVENT_WAIT: case SYS_EVENT_WAIT_BLOCK:
    case SYS_DIRECTORY_COMMIT: case SYS_TIME: case SYS_CALENDAR:
    case SYS_SYSTEM_INFO: case SYS_START_INFO: case SYS_SYSTEM_SNAPSHOT:
    case SYS_PROCESS_CREATE: case SYS_PROCESS_MANAGE: case SYS_PROCESS_LIST: case SYS_PROCESS_INFO:
    case SYS_PROCESS_RESULT:
    case SYS_CLI_INFO: case SYS_STREAM_READ: case SYS_STREAM_WRITE:
    case SYS_CHDIR: case SYS_GETCWD:
    case SYS_FILE_CONDITION: case SYS_START_DIRECTORY: case SYS_OPEN_AT:
    case SYS_FILE_READ_AT: case SYS_FILE_WRITE_AT: case SYS_FILE_STAT:
    case SYS_DIR_READ: case SYS_REMOVE_AT: case SYS_RENAME_AT:
    case SYS_FILE_STAGE: case SYS_FILE_PUBLISH: case SYS_FILE_COMMIT:
    case SYS_PIPE_CREATE: case SYS_STREAM_READY: case SYS_PIPE_LIMITS:
    case SYS_FILE_STREAM: case SYS_STREAM_INFO:
    case SYS_TERMINAL:
    case SYS_ANON_MAP: case SYS_ANON_UNMAP: case SYS_ANON_UNMAP_RANGE: case SYS_MPROTECT:
    case SYS_ANON_PURGEABLE: case SYS_ANON_LOCK: case SYS_ANON_UNLOCK:
      return 1;
    default: return 0;
    }
  }
  static bool retiredCall(u32 call) {
    if (call >= 0x117 && call <= 0x122) { return true; }
    switch (call) {
    case SYS_READ: case SYS_WRITE: case SYS_MKDIR: case SYS_REMOVE:
    case SYS_LIST: case SYS_SYNC: case SYS_MOVE: case SYS_UI_LANGUAGE: return true;
    case SYS_SPAWN: case SYS_SPAWN_TRACKED: case SYS_KILL: case SYS_PROCESS_CANCEL: case SYS_PROCESSES: case SYS_PROCESS_GROUP:
    case SYS_RUN_START: case SYS_RUN_RESULT: case SYS_RUN_READ: case SYS_RUN_LIMITS:
    case 0x111: case 0x112:
    case SYS_WINDOW: case SYS_SCENE: case SYS_EVENT: case SYS_LEASE:
    case SYS_CLIP_GET: case SYS_CLIP_SET: case SYS_WINDOW_POLICY: case SYS_WINDOW_TITLE:
    case SYS_OPEN_PATH: case SYS_FILE_CLIP: case SYS_DROP_ZONES: case SYS_WINDOW_SIZE:
      return true;
    default:
      return false;
    }
  }
  u32 dispatchSyscall(Frame* f) {
    u32 a = f->ebx, b = f->ecx, c = f->edx;
    u32* user_pd = current->space.pd;
    int n, r;
    Object* o;
    if (retiredCall(f->eax)) { return S_INVALID; }
    if (current->policy == PROCESS_STRICT && !strict_call(f->eax)) {
      return f->eax >= SYS_EXIT && f->eax < SYS_CALL_END ? S_DENIED : S_INVALID;
    }
    if ((f->eax >= SYS_DIR_GRANT && f->eax <= SYS_FILE_COMMIT && f->eax != SYS_START_DIRECTORY) || f->eax==SYS_DIRECTORY_COMMIT || f->eax==SYS_FILE_CONDITION) {
      return filesys_call(current->handles, current->cwd, current->directory, current->caps, f->eax, a, b, c,
        user_pd);
    }
    threads[currentThread]->deferMemory =
      ((f->eax == SYS_STREAM_READ || f->eax == SYS_STREAM_WRITE) && (f->edx & STREAM_BLOCK_FLAG)) ||
      (f->eax == SYS_PROCESS_RESULT && blockingResult(f->edx)) ||
      (f->eax == SYS_THREAD_JOIN && f->edx == THREAD_JOIN_BLOCK_FLAG);
    switch (f->eax) {
    case SYS_CONSOLE: {
        if (!current->workspace_frontend) {
          return S_DENIED;
        }
#if PAVONIS_REMOTE
        if (a==(u32)ConsoleOp::InstallCapacity && c==sizeof(InstallCapacity)) {
          // A boot discriminator on the HP's TSC-capable CPU, never a credential.
          static u64 boot;
          if (!boot) {
            u32 lo,hi;
            __asm__ volatile("rdtsc" : "=a"(lo),"=d"(hi));
            boot = ((u64)hi << 32) | lo;
          }
          InstallCapacity capacity{boot,fs::ext2::install_capacity()};
          return copy_to_user(user_pd,b,&capacity,sizeof(capacity));
        }
        if (a==(u32)ConsoleOp::InstallRecord && c==sizeof(InstallRecord)) {
          InstallRecord row{};
          UACCESS_TRY(copy_from_user(user_pd,&row.index,b,sizeof(row.index)));
          auto status=vfs::installed::record(row);
          if (status!=vfs::Status::Ok) { return (int)status; }
          return copy_to_user(user_pd,b,&row,sizeof(row));
        }
        if (a==(u32)ConsoleOp::InstallInstance && c==sizeof(InstallInstance)) {
          InstallInstance instance{};
          UACCESS_TRY(copy_from_user(user_pd,&instance.cursor,b,sizeof(instance.cursor)));
          while (instance.cursor<MaxProcesses) {
            const auto& p=processes[instance.cursor++];
            if (p.life==ProcessLife::Live && p.installedImage.valid()) {
              instance.pid=p.pid;
              instance.index=vfs::installed::index(p.installedImage);
              return copy_to_user(user_pd,b,&instance,sizeof(instance));
            }
          }
          return S_NOTFOUND;
        }
        if (a==(u32)ConsoleOp::InstallChange && c==sizeof(InstallChange)) {
          InstallChange initial{};
          UACCESS_TRY(copy_from_user(user_pd,&initial,b,c));
          return filesys_install(current->handles,initial);
        }
        if (a==(u32)ConsoleOp::RemoteReceive || a==(u32)ConsoleOp::RemoteTransmit) {
          if (!c || c>2102) return S_INVALID;
          UACCESS_TRY(uaccess_prepare(user_pd,b,c,a==(u32)ConsoleOp::RemoteReceive?UserAccess::WRITE:UserAccess::READ));
          return a==(u32)ConsoleOp::RemoteReceive ? serial_log::receive((u8*)b,c) : serial_log::transmit((const u8*)b,c);
        }
        if (a==(u32)ConsoleOp::RemoteBuildId && c==sizeof(PAVONIS_BUILD_ID)) return copy_to_user(user_pd,b,PAVONIS_BUILD_ID,c);
        if (a==(u32)ConsoleOp::RemoteBuildSize) return sizeof(PAVONIS_BUILD_ID);
#endif
#if PAVONIS_HP
        if (a == (u32)ConsoleOp::StopOnExit) return (b || c) ? S_INVALID : 1;
#endif
        if (a == (u32)ConsoleOp::WorkspaceCandidates) {
          if (b || c) return S_INVALID;
          return (int)fs::ext2::workspace_candidates();
        }
        if (a == (u32)ConsoleOp::WorkspaceStatus) {
          if(b || c){return S_INVALID;}
          return fs::ext2::workspace_status();
        }
        if (a == (u32)ConsoleOp::ReadKey) {
          return b || c ? S_INVALID : key_read();
        }
        if (a == (u32)ConsoleOp::Wait) {
          ConsoleWaitRequest request;
          if (c != sizeof(request)) {
            return S_INVALID;
          }
          UACCESS_TRY(copy_from_user(user_pd, &request, b, sizeof(request)));
          if (!validConsoleWait(request)) {
            return S_INVALID;
          }
          {
          sync::IrqGuard guard;
          const Object* control = handle_get(current->handles, request.control, ObjType::TERM_CONTROL, 1);
          if (!control) {
            return S_BADHANDLE;
          }
          const WaitKey key{(u32)(control - objects) + 1, control->generation, WaitReason::CONSOLE};
          if (waitOccupied(key)) {
            return S_BUSY;
          }
          r = consoleWaitReady(*control, request);
          if (r == S_AGAIN) {
            const bool retryKey=(request.interests&CONSOLE_INPUT_RETRY) && request.input_type!=TERM_RESIZE;
            if (((request.interests&CONSOLE_KEY) || retryKey) && !terminal::armConsoleKeyboard(key)) {
              return S_BUSY;
            }
            Thread& thread = *threads[currentThread];
            thread.waitConsole = request;
            thread.block(key.object, key.reason, 0);
          }
          }
          return r == S_AGAIN ? waitRegistered(f, r) : r;
        }
        if (a==(u32)ConsoleOp::View && c==sizeof(ConsoleView)) {
          const auto view=console_viewport(terminal::binding());
          return copy_to_user(user_pd,b,&view,sizeof(view));
        }
        if (a==(u32)ConsoleOp::Bind && c==sizeof(ConsoleView)) {
          ConsoleView view{};
          UACCESS_TRY(copy_from_user(user_pd,&view,b,sizeof(view)));
          if (view.size!=sizeof(view) || view.version!=ConsoleVersion) { return S_INVALID; }
          const auto device=console_viewport(terminal::binding());
          if (view.columns!=device.columns || view.rows!=device.rows) { return S_CHANGED; }
          return terminal::bindDisplay(current->handles,current->pid,view);
        }
        if (a!=(u32)ConsoleOp::Region || c!=sizeof(ConsoleRegion)) { return S_INVALID; }
        ConsoleRegion region{};
        UACCESS_TRY(copy_from_user(user_pd,&region,b,sizeof(region)));
        const auto device=console_viewport(terminal::binding());
        if (!display::valid(region,device.columns,device.rows)) { return S_INVALID; }
        static_assert(ConsoleCellBudget*sizeof(TerminalCell)<=PAGE_SIZE);
        auto* data=static_cast<TerminalCell*>(kpage_alloc());
        if (!data) { return S_NOMEM; }
        int rc=copy_from_user(user_pd,data,region.address,region.bytes);
        if (!rc && !display::validCells(region,data)) { rc=S_INVALID; }
        if (!rc) {
          sync::IrqGuard guard;
          rc=terminal::validateDisplay(current->handles,current->pid,region);
          if (!rc) { rc=console_region(region,data); }
        }
        kpage_free(data);
        return rc;
      }
    case SYS_MPROTECT:
      return startRange(mm::TransactionKind::Protect, a, b, c);
    case SYS_ANON_MAP:
      return b || c ? (u32)S_INVALID : anon_map(current, a);
    case SYS_ANON_UNMAP:
      return b || c ? S_INVALID : startRange(mm::TransactionKind::UnmapAllocation, a, 0);
    case SYS_ANON_UNMAP_RANGE:
      return c ? S_INVALID : startRange(mm::TransactionKind::UnmapRange, a, b);
    case SYS_ANON_PURGEABLE:
      return c ? S_INVALID : anon_purgeable(current, a, (AnonPurgeableOp)b);
    case SYS_ANON_LOCK:
    case SYS_ANON_UNLOCK:
      return b || c ? S_INVALID : anon_lock(current, a, f->eax == SYS_ANON_LOCK);
    case SYS_RECLAIM_SCORE:
      if (!current->caps) {
        return S_DENIED;
      }
      if (c) {
        return S_INVALID;
      }
      switch ((ReclaimScoreOp)a) {
      case ReclaimScoreOp::Query: {
        const i32 priority = current->reclaimScore;
        return copy_to_user(user_pd, b, &priority, sizeof(priority));
      }
      case ReclaimScoreOp::Set:
        if (b > (u32)ReclaimClass::Background) {
          return S_INVALID;
        }
        if ((i32)b < current->reclaimScore) {
          return S_DENIED;
        }
        if (current->reclaimScore != (i16)b) {
          current->reclaimScore = (i16)b;
        }
        return S_OK;
      }
      return S_INVALID;
    case SYS_WORKSPACE:
      if(!current->workspace_frontend || a || b || c){
        return S_DENIED;
      }
      return filesys_root_directory(current->handles,"/",FS_RIGHTS);
    case SYS_TERMINAL: {
        if (b!=sizeof(TerminalRequest) || c) {
          return S_INVALID;
        }
        TerminalRequest request;
        UACCESS_TRY(copy_from_user(user_pd, &request, a, sizeof(request)));
        WaitReason waitOp = WaitReason::NONE; u32 timeout = request.extra;
        const bool drawing=request.op==TERM_WRITE && request.value && request.extra;
        if (drawing) {
          waitOp=WaitReason::TERM_WRITE;
          timeout=0;
        } else if (request.op == TERM_READ && request.value == TERM_READ_BLOCK) {
          waitOp = WaitReason::TERM_READ;
          request.value = 0;
        } else if (request.op == TERM_MODE && !request.extra) {
          waitOp = WaitReason::TERM_INPUT;
        } else if (request.op == TERM_WAIT_INPUT) {
          waitOp = WaitReason::TERM_INPUT;
        } else if ((request.op == TERM_EDIT || request.op == TERM_EDIT_STATUS) &&
                   request.extra == TERM_EDIT_BLOCK) {
          waitOp = WaitReason::TERM_EDIT_ACK;
          timeout = 0;
        }
        if (waitOp != WaitReason::NONE) {
          if (timeout > STREAM_WAIT_MAX) {
            return S_INVALID;
          }
          if (!drawing) { request.extra=0; }
        }
        threads[currentThread]->deferMemory = waitOp != WaitReason::NONE;
        r = terminal_call(current->handles, current->pid, current->policy, &request, user_pd, waitOp == WaitReason::TERM_READ);
        if (waitOp != WaitReason::NONE && waitNeeded(r)) {
          o = handle_get(current->handles, request.handle, ObjType::TERM_CLIENT, 0);
          if (o) { r = blockTerminal(f, o, request, waitOp, timeout, r); }
        }
        return r;
      }
    case SYS_PIPE_CREATE: {
        if (c < sizeof(PipePair)) {
          return S_INVALID;
        }
        UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(PipePair), UserAccess::WRITE));
        PipePair pair; r = pipe_create(current->handles, a, &pair, user_pd);
        if (!r) {
          memcpy((void*)b, &pair, sizeof(pair));
        }
        return r;
      }
    case SYS_PIPE_LIMITS: {
        if (c || b < sizeof(PipeLimits)) {
          return S_INVALID;
        }
        UACCESS_TRY(uaccess_prepare(user_pd, a, sizeof(PipeLimits), UserAccess::WRITE));
        PipeLimits limits; pipe_limits(&limits); memcpy((void*)a, &limits, sizeof(limits)); return 0;
      }
    case SYS_FILE_STREAM:
      return c ? S_INVALID : filesys_stream(current->handles,a,b);
    case SYS_STREAM_INFO: {
        if (c!=sizeof(StreamInfo)) return S_INVALID;
        StreamInfo info{sizeof(info),1};
        if ((o=handle_get(current->handles,a,ObjType::FILE_STREAM,0))) {
          int rc=filesys_stream_info(o,info);
          if (rc) return rc;
        } else if (handle_get(current->handles,a,ObjType::PIPE_READ,1)) {
          info.type=STREAM_PIPE; info.mode=STREAM_MODE_READ;
        } else if (handle_get(current->handles,a,ObjType::PIPE_WRITE,2)) {
          info.type=STREAM_PIPE; info.mode=STREAM_MODE_WRITE;
        } else if (handle_get(current->handles,a,ObjType::TERM_CLIENT,0)) {
          info.type=STREAM_TERMINAL;
          const u32 rights=current->handles.rights(a);
          if (rights & (1|2)) info.mode|=STREAM_MODE_READ;
          if (rights & (1|4)) info.mode|=STREAM_MODE_WRITE;
          if (!info.mode) return S_BADHANDLE;
        } else return S_BADHANDLE;
        return copy_to_user(user_pd,b,&info,sizeof(info));
      }
    case SYS_STREAM_READY: {
        if (b || c) {
          return S_INVALID;
        }
        if ((o=handle_get(current->handles,a,ObjType::FILE_STREAM,0))) return filesys_stream_ready(o);
        if(handle_get(current->handles,a,ObjType::TERM_CLIENT,0)){
          TerminalRequest q={TERM_READY,a,0,0,0,0};
          return terminal_call(current->handles,current->pid,current->policy,&q,user_pd);
        }
        o = handle_get(current->handles, a, ObjType::PIPE_READ, 1);
        if (!o) {
          o = handle_get(current->handles, a, ObjType::PIPE_WRITE, 2);
        }
        if (o) {
          if (o->type == ObjType::PIPE_WRITE) {
            const u32 reader = pipe_peer(o);
            if (reader && pipeWritersQueued(reader)) return 0;
          }
          return pipe_ready(o);
        }
        return S_BADHANDLE;
      }
    case SYS_GETCWD: {
      if (c || !a || !b) { return S_INVALID; }
      if (!current->cwd) { return S_NOTFOUND; }
      auto* snapshot = vfs::share_cwd(current->cwd);
      const char* name = vfs::cwd_name(snapshot);
      const u32 bytes = strlen(name) + 1;
      int status = bytes > b ? S_LIMIT : uaccess_prepare(user_pd, a, bytes, UserAccess::WRITE);
      if (!status) { memcpy((void*)a, name, bytes); }
      vfs::drop_cwd(snapshot);
      return status;
    }
    case SYS_CHDIR:
      if (b || c) { return S_INVALID; }
      if (current->cwd && !handle_get(current->handles,current->directory,ObjType::DIRECTORY,FS_LOOKUP)) return S_BADHANDLE;
      return filesys_chdir(current->cwd, user_pd, a);
    case SYS_START_DIRECTORY: {
        if (a || b || c) {
          return S_INVALID;
        }
        u32 directory = current->directory;
        if (!directory) {
          return S_NOTFOUND;
        }
        return handle_get(current->handles, directory, ObjType::DIRECTORY, 0)
        ? (int)directory : S_BADHANDLE;
      }
    case SYS_PROCESS_MANAGE:
      if (b == (u32)ProcessManageOp::CancelJob) {
        if (!a || c) return S_INVALID;
        return terminal::cancelJob(current->sessionId, current->pid, a);
      }
      if (b == (u32)ProcessManageOp::TakeInterrupt) {
        if (a || c) return S_INVALID;
        return terminal::takeInterrupt(current->sessionId, current->pid);
      }
      if (b == (u32)ProcessManageOp::Continue) {
        if (!a || (c & ~PROCESS_FOREGROUND)) return S_INVALID;
        return terminal::startJob(current->sessionId, current->pid, a, c != 0);
      }
      if (b != (u32)ProcessManageOp::Cancel || c) { return S_INVALID; }
      return manage(a);
    case SYS_PROCESS_LIST: {
      if (b != sizeof(ProcessList) || c) { return S_INVALID; }
      ProcessList query;
      UACCESS_TRY(copy_from_user(user_pd, &query, a, sizeof(query)));
      if (query.size != sizeof(query) || query.version != 2 || query.capacity > MaxProcesses ||
          query.stride < ProcessInfoV2Prefix || query.stride > PAGE_SIZE) { return S_INVALID; }
      for (;;) {
        u32 epoch = userAccessEpoch();
        UACCESS_TRY(uaccess_prepare(user_pd, a, sizeof(query), UserAccess::WRITE));
        if (query.capacity) { UACCESS_TRY(uaccess_prepare(user_pd, query.buffer, query.capacity * query.stride, UserAccess::WRITE)); }
        if (epoch == userAccessEpoch()) { break; }
      }
      query.count = 0;
      for (const auto& process : processes) {
        if (!process.pid || query.count == query.capacity) { continue; }
        if (!current->workspace_frontend && (!current->sessionId || current->sessionId != process.sessionId)) { continue; }
        ProcessInfoV2 info; information(process, info, canManage(*current, process));
        memcpy(reinterpret_cast<void*>(query.buffer + query.count++ * query.stride), &info, query.stride < sizeof(info) ? query.stride : sizeof(info));
      }
      memcpy(reinterpret_cast<void*>(a), &query, sizeof(query)); return S_OK;
    }
    case SYS_PROCESS_INFO: {
      if (c < ProcessInfoV2Prefix || c > PAGE_SIZE) { return S_INVALID; }
      u32 header[2]; UACCESS_TRY(copy_from_user(user_pd, header, b, sizeof(header)));
      if (header[0] != c || header[1] != 2) { return S_INVALID; }
      UACCESS_TRY(uaccess_prepare(user_pd, b, c < sizeof(ProcessInfoV2) ? c : sizeof(ProcessInfoV2), UserAccess::WRITE));
      Process* target = findProcess(a);
      if (!target) { return S_NOTFOUND; }
      if (!canManage(*current, *target)) { return S_DENIED; }
      ProcessInfoV2 info; information(*target, info, true);
      memcpy(reinterpret_cast<void*>(b), &info, c < sizeof(info) ? c : sizeof(info)); return S_OK;
    }
    case SYS_PROCESS_CREATE: {
      if (!c || b < __builtin_offsetof(ProcessCreateSpec, job) || b > PAGE_SIZE || (b & 3)) { return S_INVALID; }
      ProcessCreateSpec spec{};
      UACCESS_TRY(uaccess_prepare(user_pd, a, b, UserAccess::READ));
      memcpy(&spec, (const void*)a, b < sizeof(spec) ? b : sizeof(spec));
      if (spec.size != b || (spec.job > PROCESS_NEW_JOB && spec.job < 129) || spec.request_id || (spec.job && spec.control)) { return S_INVALID; }
      if (spec.reserved[0] || spec.reserved[1] || (spec.startup_flags & ~(INHERIT_FS | STARTUP_VECTOR)) ||
          ((spec.startup_flags & INHERIT_FS) && (spec.control || spec.directory || spec.directory_rights))) { return S_INVALID; }
      for (u32 i = sizeof(spec); i < b; ++i) {
        if (reinterpret_cast<const u8*>(a)[i]) { return S_INVALID; }
      }
      if (int error = vectorSize(spec)) return error;
      struct ImagePath {
        char* text = static_cast<char*>(kmalloc(4096));
        ~ImagePath() { kfree(text); }
      } imagePath;
      if (!imagePath.text) { return S_NOMEM; }
      UACCESS_TRY(copy_string_from_user(user_pd, imagePath.text, spec.path, 4096));
      for (;;) {
        const u32 epoch = userAccessEpoch();
        UACCESS_TRY(uaccess_prepare(user_pd, c, sizeof(u32), UserAccess::WRITE));
        if (spec.argc) { UACCESS_TRY(uaccess_prepare(user_pd, spec.offsets, spec.argc * 4, UserAccess::READ)); }
        if (spec.envc) { UACCESS_TRY(uaccess_prepare(user_pd, spec.env_offsets, spec.envc * 4, UserAccess::READ)); }
        if (spec.argv_bytes || spec.env_bytes) { UACCESS_TRY(uaccess_prepare(user_pd, spec.argv, spec.argv_bytes + spec.env_bytes, UserAccess::READ)); }
        if (epoch == userAccessEpoch()) { break; }
      }
      u32 pid = 0;
      int result = createProcess(spec, imagePath.text, pid, c);
      if (result >= 0) { *reinterpret_cast<u32*>(c) = pid; }
      return result;
    }
    case SYS_CLI_INFO: {
        if (c || b < sizeof(CliInfo)) {
          return S_INVALID;
        }
        UACCESS_TRY(uaccess_prepare(user_pd, a, sizeof(CliInfo), UserAccess::WRITE));
        if (!current->completion_object) {
          return S_NOTFOUND;
        }
        RunData* run = completions[objects[current->completion_object - 1].value].run;
        if (!run) {
          return S_NOTFOUND;
        }
        if (run->cli.argc > RUN_ARGC || run->cli.argv_bytes > RUN_ARGS) return S_LIMIT;
        memcpy((void*)a, &run->cli, sizeof(CliInfo)); return 0;
      }
    case SYS_STREAM_READ:
    case SYS_STREAM_WRITE: {
        int reading = f->eax == SYS_STREAM_READ;
        int blocking = (c & STREAM_BLOCK_FLAG) != 0;
        const u32 bytes = c & ~STREAM_BLOCK_FLAG;
        if (bytes > STREAM_IO_MAX || (blocking && f->esi > STREAM_WAIT_MAX)) return S_INVALID;
        if ((o=handle_get(current->handles,a,ObjType::FILE_STREAM,reading ? FS_READ : FS_WRITE))) {
          // File I/O owns its sleep and recovery path, never a pipe wait ticket.
          struct MemoryScope {
            bool& flag;
            bool saved;
            explicit MemoryScope(bool& value) : flag(value), saved(value) { flag=false; }
            ~MemoryScope() { flag=saved; }
          } scope(threads[currentThread]->deferMemory);
          return filesys_stream_io(o,reading,user_pd,b,bytes);
        }
        o = handle_get(current->handles, a, ObjType::TERM_CLIENT, 0);
        if (o) {
          // Save the same bounded prefix for the first attempt and every wake.
          const u32 prefix = bytes > TERMINAL_IO_MAX ? TERMINAL_IO_MAX : bytes;
          TerminalRequest request{reading ? TERM_READ : TERM_WRITE, a, b, prefix, 0, 0};
          r = terminal_call(current->handles, current->pid, current->policy, &request, user_pd, blocking);
          if (blocking && waitNeeded(r)) {
            r = blockTerminal(f, o, request, reading ? WaitReason::TERM_READ : WaitReason::TERM_WRITE, f->esi, r);
          }
          return r;
        }
        o = pipe_handle(a, reading);
        if (o) {
          r = transfer_pipe(a, reading, b, bytes);
          if (blocking && waitNeeded(r)) {
            if (!reading) threads[currentThread]->waitPipeMinimum = pipe_write_minimum(o, bytes);
            const u32 peer = pipe_peer(o);
            r = blockWait(f, peer ? peer : (u32)(o - objects) + 1,
              reading ? WaitReason::PIPE_READ : WaitReason::PIPE_WRITE, f->esi, r, a);
          }
          return r;
        }
        return S_BADHANDLE;
      }
    case SYS_PROCESS_RESULT: {
        o = handle_get(current->handles, a, ObjType::PROCESS, PROCESS_WAIT);
        r = user_completion_result(f, o);
        if (blockingResult(c) && waitNeeded(r)) {
          if (!a) return blockWait(f, (u32)(current-processes)+1, WaitReason::ANY_CHILD, f->esi, r);
          r = blockWait(f, (u32)(o - objects) + 1, WaitReason::COMPLETION, f->esi, r, a);
        }
        return r;
      }
    case SYS_KLOG_READ:
      static_assert(KERNEL_LOG_BYTES==KLOG_CAPACITY);
      if (c || !b || b>KERNEL_LOG_BYTES) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd,a,b,UserAccess::WRITE));
      return (int)klog_read((void*)a,b);
    case SYS_SYSTEM_SNAPSHOT: {
        if (c || b < sizeof(SystemSnapshot)) return S_INVALID;
        UACCESS_TRY(uaccess_prepare(user_pd,a,sizeof(SystemSnapshot),UserAccess::WRITE));
        SystemSnapshot info{};
        {
          // No user access or page walks while IRQ0 is masked.
          sync::IrqGuard guard;
          const auto low=mm::page_pool_low(), high=mm::page_pool_high();
          info={sizeof(info),SYSTEM_SNAPSHOT_VERSION,kernel_ticks64(),pit::Hz,PAGE_SIZE,
                low.published,low.free,high.published,high.free};
        }
        memcpy((void*)a,&info,sizeof(info));
        return S_OK;
      }
    case SYS_SYSTEM_INFO: {
        if (c || b < sizeof(SystemInfo)) {
          return S_INVALID;
        }
        SystemInfo info = {sizeof(SystemInfo), 1, SYSTEM_FEATURES, pit::Hz,
          MaxProcesses, MaxThreads, HANDLES, OBJECTS, 0, USER_ARGUMENTS - USER_BASE, USER_MAIN_STACK_BYTES, 0};
        info.max_file=0; // No global file-size ceiling; v2 I/O remains bounded.
        return copy_to_user(user_pd, a, &info, sizeof(info));
      }
    case SYS_START_INFO: {
        if (c || b < sizeof(StartInfo)) {
          return S_INVALID;
        }
        StartInfo info = {sizeof(StartInfo), 1, current->policy, current->caps,
          SYSTEM_FEATURES, 0};
        return copy_to_user(user_pd, a, &info, sizeof(info));
      }
    case SYS_CALENDAR: {
        if (c || b < sizeof(CalendarTime)) {
          return S_INVALID;
        }
        UACCESS_TRY(uaccess_prepare(user_pd, a, sizeof(CalendarTime), UserAccess::WRITE));
        RtcDateTime date; int result=rtc_read(&date);
        if(!result){CalendarTime out={sizeof(out),1,date.year,date.month,date.day,date.hour,date.minute,date.second};memcpy((void*)a,&out,sizeof(out));}
        return result;
      }
    case SYS_TIME:
      if (b < sizeof(TimeOfDay)) {
        return S_INVALID;
      }
      UACCESS_TRY(uaccess_prepare(user_pd, a, sizeof(TimeOfDay), UserAccess::WRITE));
      {
        TimeOfDay value;
        int result = rtc_time(&value);
        if (!result) {
          *(TimeOfDay*)a = value;
        }
        return result;
      }
    case SYS_DUP:
      return handle_duplicate(current->handles, a, b);
    case SYS_EXIT:
      current->retire(PROCESS_EXITED, (int)a);
      leave();
      return 0;
    case SYS_YIELD:
      threads[currentThread]->sleep(a > 1000 ? 1000 : a);
      suspendCurrent();
      return 0;
    case SYS_TICKS:
#ifdef PAVONIS_SHELL_BRIDGE
      if (current->stopProbe && a == 0x919) { current->stopOnPublish = true; return S_OK; }
      if (current->stackProbe) {
        if (a == 0x915) { return (int)mm::page_watermark(); }
        if (a == 0x916) { return (int)current->lowStackPages; }
        if (a == 0x917) { return (int)current->kernelStackPages; }
        if (a == 0x918) { return (int)current->space.stackPages; }
      }
      if (a == 0x912 && threads[currentThread]->irqProbe) {
        const u32 begin = ticks;
        for (u32 spins = 0; ticks - begin < 3 && spins < 200000000u; ++spins) { __asm__ volatile("pause"); }
        if (ticks - begin < 3) { return S_TIMEOUT; }
        pr_debug("TASK long syscall IRQ progress PASS\n");
      }
#endif
      return (int)ticks;
    case SYS_LOG:
      if (c > 1024) {
        return S_INVALID;
      }
      UACCESS_TRY(uaccess_prepare(user_pd, a, c, UserAccess::READ));
#ifdef PAVONIS_SHELL_BRIDGE
      if(readyMarker(current->testReadyMarker,(const char*)a,c)) {
        if(testReadyOwner) { return S_BUSY; }
        testReadyOwner=current;testReadyReleased=false;
        klog_write_bytes((const void*)a,c);
        const u32 deadline=ticks+30000;
        while(!testReadyReleased && (i32)(ticks-deadline)<0) {
          const u32 epoch=testReadyQueue.epoch();
          if(!testReadyQueue.wait(epoch,deadline)) { break; }
        }
        const bool released=testReadyReleased;
        testReadyOwner=nullptr;testReadyReleased=false;
        return released?(int)c:S_TIMEOUT;
      }
#endif
      klog_write_bytes((const void*)a, c);
      return (int)c;
    case SYS_CLOSE:
      return handle_close(current->handles, a);
    case SYS_THREAD_CREATE:
      return createThread(a, b, c);
    case SYS_THREAD_JOIN: {
      Thread& caller = *threads[currentThread];
      int result = joinResult(caller, *f);
      if (waitNeeded(result) && c == THREAD_JOIN_BLOCK_FLAG) {
        Thread* target = threadTarget(a);
        target->joiner = &caller;
        caller.joinTarget = target;
        result = blockWait(f, target->index + 1, WaitReason::JOIN, f->esi, result);
      } else { caller.releaseJoinClaim(); }
      return result;
    }
    case SYS_THREAD_DETACH:
      return detachThread(a, b, c);
    case SYS_THREAD_EXIT_CODE:
      if (b || c) { return S_INVALID; }
      exitThread((int)a);
      return S_OK;
    case SYS_EVENT_CREATE:
      n = object_new(ObjType::EVENT, 0);
      if (n < 0) {
        return n;
      }
      r = handle_open(current->handles, n, 3);
      if (r < 0) { object_unref(n); }
      return r;
    case SYS_EVENT_SET:
      o = handle_get(current->handles, a, ObjType::EVENT, 2);
      if (!o) {
        return S_BADHANDLE;
      }
      o->value = !!b;
      if (o->value) {
        notify((u32)(o - objects) + 1, WaitReason::EVENT, true);
      }
      return 0;
    case SYS_EVENT_WAIT_BLOCK:
      if (b > STREAM_WAIT_MAX || c) {
        return S_INVALID;
      }
      o = handle_get(current->handles, a, ObjType::EVENT, 1);
      if (!o) {
        return S_BADHANDLE;
      }
      if (o->value) {
        return S_OK;
      }
      return blockWait(f, (u32)(o - objects) + 1, WaitReason::EVENT, b, S_AGAIN, a);
    case SYS_EVENT_WAIT:
      o = handle_get(current->handles, a, ObjType::EVENT, 1);
      if (!o) {
        return S_BADHANDLE;
      }
      return o->value ? 0 : S_AGAIN;
    default:
      return S_INVALID;
    }
  }
  static u32 processInfoState(ProcessLife life) {
    switch (life) {
    case ProcessLife::Empty: return PROCESS_STATE_EMPTY;
    case ProcessLife::Building: return PROCESS_STATE_BUILDING;
    case ProcessLife::Live: return PROCESS_STATE_ACTIVE;
    case ProcessLife::Terminating: return PROCESS_STATE_TERMINATING;
    case ProcessLife::Cleaning: return PROCESS_STATE_CLEANING;
    }
    panic("Invalid process lifecycle", (u32)life, 0);
    __builtin_unreachable();
  }

#ifdef PAVONIS_SHELL_BRIDGE
  // ShellBridge only. Sample synchronously, without allocating or opening handles.
  void testJobPools(const char* phase, u32 shell, u32 group, u32 members) {
    u32 live=0, retiring=0, records=0, occupied=0, pipes=0, handles=0;
    for (auto& p : processes) {
      if (p.life==ProcessLife::Empty) { continue; }
      ++live;
      if (p.life==ProcessLife::Terminating || p.life==ProcessLife::Cleaning) { ++retiring; }
      if (p.pid==shell) {
        for (u32 i=p.handles.nextSlot(0); i<HANDLES; i=p.handles.nextSlot(i+1)) { ++handles; }
      }
    }
    for (const auto& c : completions) { if (c.used) { ++records; } }
    for (const auto& o : objects) {
      if (!o.refs) { continue; }
      ++occupied;
      if (o.type==ObjType::PIPE_READ || (o.type==ObjType::PIPE_WRITE && !pipe_peer(&o))) { ++pipes; }
    }
    const u32 values[]={group,members,handles,live,retiring,records,occupied,pipes,free_pages};
    pr_debug("CHAIN POOLS "); pr_debug(phase);
    for (u32 value : values) { pr_debug(" "); pr_debug_hex(value); }
    pr_debug("\n");
  }
  int list(ProcessSnapshot* out, u32 cap) {
    u32 count = 0;
    for (int i = 0; i < MaxProcesses && count < cap; i++) {
      if (processes[i].pid) {
        Process* p = &processes[i];
        ProcessSnapshot* v = &out[count++];
        memset(v, 0, sizeof(*v));
        v->pid = p->pid;
        v->state = p->life == ProcessLife::Live && p->jobStopped ? (u32)PROCESS_STATE_STOPPED : processInfoState(p->life);
        v->exit_code = p->code;
        memcpy(v->name, p->name, 32);
        for (const auto& t : p->thread) {
          if (t.state != ThreadState::UNUSED && t.state != ThreadState::EXITED) {
            v->threads++;
          }
        }
        v->pages = p->space.pages_used + p->space.stackPages;
      }
    }
    return (int)count;
  }
#endif

  static void information(const Process& p, ProcessInfoV2& out, bool detail) {
    out = {}; out.size = sizeof(out); out.version = 2;
    out.pid = p.pid; out.parent_pid = p.parentPid; out.session = p.sessionId;
    out.state = processInfoState(p.life); out.started_tick = p.startedTick; out.started = p.started;
    out.scheduling_class = (u32)p.schedulingClass;
    out.scheduling_levels = p.schedulingClass == SchedulingClass::User ? UserLevels : 1;
    out.scheduling_level = out.scheduling_levels - 1;
    bool ready = false;
    for (const auto& thread : p.thread) {
      if (thread.state != ThreadState::UNUSED && thread.state != ThreadState::EXITED) {
        ++out.threads; const u32 rank=effectiveRank(thread); const u32 level=rank>=2 ? rank-2 : 0;
        if(level<out.scheduling_level) { out.scheduling_level=level; }
      }
      if (thread.state == ThreadState::READY || thread.state == ThreadState::RUNNING) { ready = true; }
    }
    if (p.life == ProcessLife::Live && p.jobStopped) { out.state = PROCESS_STATE_STOPPED; }
    else if (p.life == ProcessLife::Live && !ready) { out.state = PROCESS_STATE_WAITING; }
    out.cpu_us = microseconds(cycles(p)); out.user_us = userTime(p, out.cpu_us);
    out.system_us = out.cpu_us - out.user_us; out.children_us = microseconds(p.childCycles);
    out.anonymous_pages = p.space.pages_used; out.stack_pages = p.space.stackPages + p.space.mainStackPages;
    out.resident_pages = p.space.residentPages;
    memcpy(out.name, p.name, sizeof(out.name));
    if (detail) {
      for (const auto* node = mm::vma_first(p.space.vma_root); node; node = mm::vma_next(node)) {
        if (node->type == VmaType::Stack) { out.stack_reserved += node->pageCount * PAGE_SIZE; }
        if (node->type == VmaType::Image || node->type == VmaType::Bss) { out.image_bytes += node->pageCount * PAGE_SIZE; }
      }
    }
  }
  int alive(u32 pid) {
    Process* p = findProcess(pid);
    return p && p->life == ProcessLife::Live;
  }

  void reapAndExpireRuns() { expireTimers(ticks, &maintenanceBudget); }

  static bool reclaimEligible(const Process& process) {
    if (process.life != ProcessLife::Live || accessClosed(process) || !process.space.pd || process.reclaimScore < 0) { return false; }
    if (process.deviceWaiters || terminal::protectsShell(process.sessionId, process.pid)) { return false; }
#ifdef PAVONIS_SHELL_BRIDGE
    if (process.reclaimHarness) { return false; }
#endif
    return true;
  }

  ReclaimProgress purgeOneRegion(ReclaimScope scope) {
    Process* p = nullptr; VmaNode* n = nullptr;
    const auto selected = selectPurge(scope, p, n);
    if (selected != ReclaimProgress::Released) { return selected; }
    if (!p || !n || accessClosed(*p)) { return ReclaimProgress::ScanPending; }
    if (!maintenanceBudget.take(mm::MaintenanceWork::Index)) { return ReclaimProgress::ScanPending; }
    auto& tx = p->space.transaction;
    tx = {}; tx.phase = TransactionPhase::Prepare;
    tx.base = tx.validate = tx.pages.address = n->startPage * PAGE_SIZE;
    tx.end = tx.base + n->pageCount * PAGE_SIZE;
    tx.expected = n->resident; tx.identity = n->identity; tx.revision = n->revision;
    tx.lowBefore = mm::page_pool_low().free; tx.highBefore = mm::page_pool_high().free;
    transactionIndex(*p, true);
    pr_debug("MEM transaction prepare pid="); pr_debug_hex(p->pid); pr_debug("\n");
    return ReclaimProgress::ScanPending;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  static u32 holdKind, holdPhase, holdPid, holdDeadline;
  bool testTransactionHold(u32 kind, u32 phase) {
    if (kind>2 || phase>3 || (kind && !phase)) { return false; }
    holdKind=kind; holdPhase=phase; holdPid=0; holdDeadline=ticks+1000; return true;
  }
  static bool transactionHeld(Process& p) {
    const auto& tx=p.space.transaction;
    const u32 kind=tx.kind==mm::TransactionKind::Purge ? 2 : 1;
    const u32 phase=tx.stage==mm::RangeStage::Detach || tx.stage==mm::RangeStage::Insert ? 3 : tx.phase==TransactionPhase::Prepare ? 1 : 2;
    if(!holdKind || (i32)(ticks-holdDeadline)>=0 || p.life!=ProcessLife::Live ||
       (holdPid && holdPid!=p.pid) || (!streq(p.name,"reclaim.xqtb") && !streq(p.name,"probe.xqtb")) || kind!=holdKind || phase!=holdPhase) { return false; }
    if(!holdPid) { holdPid=p.pid; pr_debug("MEM test transaction held pid="); pr_debug_hex(p.pid); pr_debug("\n"); }
    return true;
  }
#else
  static bool transactionHeld(Process&) { return false; }
#endif
  static void completeTransaction(Process& p) {
    auto& tx = p.space.transaction;
#ifdef PAVONIS_SHELL_BRIDGE
    if (p.space.traceRange && tx.kind != mm::TransactionKind::Purge) {
      pr_debug("MEM range done pid="); pr_debug_hex(p.pid);
      pr_debug(" kind="); pr_debug_hex((u32)tx.kind); pr_debug(" code="); pr_debug_hex((u32)tx.result); pr_debug("\n");
    }
#endif
    Thread* initiator = tx.kind != mm::TransactionKind::Purge && tx.initiator < GlobalThreads ? threads[tx.initiator] : nullptr;
    const int result = tx.result;
    ++memory_maintenance_stats.transactionsDone;
    memory_maintenance_stats.releasedLow += tx.releasedLow; memory_maintenance_stats.releasedHigh += tx.releasedHigh;
    tx = {}; transactionIndex(p, false); openAccess(p); requestPurge();
    if (initiator && initiator->process == &p) { initiator->waitResult = result; if (initiator->state != ThreadState::RUNNING) { enqueueReady(*initiator); } }
  }
  static bool executeRangeBatch(Process& p, mm::MaintenanceBudget& budget) {
    auto& tx = p.space.transaction;
    const mm::RangeHooks hooks{&p,
      [](void* owner, VmaNode& node) { forgetReclaim(*static_cast<Process*>(owner), node); },
      [](void* owner, VmaNode& node) { refreshReclaim(*static_cast<Process*>(owner), node); }};
    const bool preparing = tx.phase == TransactionPhase::Prepare;
    const bool metadata = tx.stage == mm::RangeStage::Detach || tx.stage == mm::RangeStage::Insert;
    const bool done = mm::range_step(p.space, budget, hooks);
#ifdef PAVONIS_SHELL_BRIDGE
    if (preparing && tx.phase == TransactionPhase::Commit && p.space.traceRange) {
      pr_debug("MEM range commit pid="); pr_debug_hex(p.pid); pr_debug("\n");
    }
    if (!metadata && (tx.stage == mm::RangeStage::Detach || tx.stage == mm::RangeStage::Insert) && p.space.traceRange) {
      pr_debug("MEM range metadata pid="); pr_debug_hex(p.pid); pr_debug("\n");
    }
#else
    (void)preparing; (void)metadata;
#endif
    return done;
  }
  void serviceTransactions() {
    using Work = mm::MaintenanceWork;
    Process* p = nullptr;
    for (u32 scanned = 0; scanned < (MaxProcesses + 31) / 32; ++scanned) {
      if (!maintenanceBudget.take(Work::Owner)) { return; }
      const u32 word = (transactionNext / 32 + scanned) % ((MaxProcesses + 31) / 32);
      u32 bits = transactionOwners[word];
      if (!scanned) { bits &= ~0u << (transactionNext % 32); }
      if (bits) { transactionNext = word * 32 + (u32)__builtin_ctz(bits); p = &processes[transactionNext]; break; }
    }
    if (!p) { transactionNext = 0; return; }
    transactionNext = ((u32)(p - processes) + 1) % MaxProcesses;
    auto& tx = p->space.transaction;
    if (p->life != ProcessLife::Live || tx.phase == TransactionPhase::None) { transactionIndex(*p, false); return; }
    if (transactionHeld(*p)) { return; }
    if (!maintenanceBudget.available(36)) { return; }
    u32 visits = 0;
    auto* n = mm::vma_find_exact(p->space.vma_root, tx.base / PAGE_SIZE, &visits);
    if (visits > 32 || !maintenanceBudget.take(Work::Vma, visits)) { panic("Transaction VMA budget", p->pid, visits); }
    if (!n || n->identity != tx.identity || n->revision != tx.revision) {
      if (tx.phase != TransactionPhase::Prepare) { panic("Changed committed transaction", p->pid, tx.base); }
      maintenanceBudget.take(Work::Rollback); tx = {}; transactionIndex(*p, false); openAccess(*p); return;
    }
    // TODO(8.7审查)：Prepare 逐个 PTE 重数驻留页，再和精确维护的 n->resident 比对；identity/revision 已能发现变化，
    // 这次扫描多余，还拉长受害进程的门禁冻结。purge 也仍有自己的一套 prepare/commit，只和范围事务共用 AddressTransaction。
    if (tx.phase == TransactionPhase::Prepare) {
      while (tx.validate < tx.end && maintenanceBudget.available(2)) {
        maintenanceBudget.take(Work::Table);
        if (!paging_user_table_info(p->space.pd, tx.validate).present) {
          const u32 next = (pde_index(tx.validate) + 1) * TABLE_BYTES;
          tx.validate = next < tx.end ? next : tx.end; continue;
        }
        maintenanceBudget.take(Work::Pte);
        const u32 entry = paging_user_entry(p->space.pd, tx.validate);
        if (entry & PAGE_PRESENT) { ++tx.seen; }
        tx.validate += PAGE_SIZE;
      }
      if (tx.validate != tx.end) { return; }
      if (tx.seen != tx.expected || !canPurge(*n)) {
        tx = {}; transactionIndex(*p, false); openAccess(*p); return;
      }
      tx.phase = TransactionPhase::Commit;
      pr_debug("MEM transaction commit pid="); pr_debug_hex(p->pid); pr_debug("\n");
    }
    if (transactionHeld(*p)) { return; }
    if (tx.phase == TransactionPhase::Commit) {
      const auto before = tx.pages.freed;
      const u32 low = mm::page_pool_low().free, high = mm::page_pool_high().free;
      const bool done = paging_user_release_step(p->space.pd, tx.pages, tx.end, false, maintenanceBudget);
      const u32 pages = tx.pages.freed.total() - before.total(), lowPages = tx.pages.freed.low - before.low;
      if (pages > p->space.pages_used || pages > n->resident || lowPages > p->space.lowAnonPages || lowPages > p->space.lowUserPages) {
        panic("Transaction resident ownership", p->pid, pages);
      }
      p->space.pages_used -= pages; p->space.residentPages -= pages; n->resident -= pages; p->space.lowUserPages -= lowPages; p->space.lowAnonPages -= lowPages;
      tx.releasedLow += mm::page_pool_low().free - low; tx.releasedHigh += mm::page_pool_high().free - high;
      if (!done) { return; }
      tx.phase = TransactionPhase::Complete;
    }
    if (!maintenanceBudget.take(Work::Index, 2)) { return; }
    n->setFlag(VmaNode::Flag::Purged, true); refreshReclaim(*p, *n);
    pr_debug("MEM purge pid="); pr_debug_hex(p->pid); pr_debug(" base="); pr_debug_hex(tx.base);
    pr_debug(" pages="); pr_debug_hex(tx.expected); pr_debug(" pass="); pr_debug_hex(task_schedule_stats.passes);
    pr_debug(" low_before="); pr_debug_hex(tx.lowBefore); pr_debug(" low_after="); pr_debug_hex(tx.lowBefore + tx.releasedLow);
    pr_debug(" high_before="); pr_debug_hex(tx.highBefore); pr_debug(" high_after="); pr_debug_hex(tx.highBefore + tx.releasedHigh); pr_debug("\n");
    completeTransaction(*p);
  }

  ReclaimProgress reclaimLowest(ReclaimScope scope, Process* requester) {
    if (maintenanceCommitted || transactionWork() || object_cleanup_work()) { return ReclaimProgress::ScanPending; }
    if (!maintenanceBudget.owners(MaxProcesses)) { return ReclaimProgress::ScanPending; }
    if (cleanupWork()) { return ReclaimProgress::ScanPending; }
    if (scope == ReclaimScope::High) { return ReclaimProgress::Exhausted; }
    const bool low = scope == ReclaimScope::Low;
    // Selection cannot survive a scheduler turn: candidates and watermarks may
    // change before the next turn. Reserve the entire fixed-size scan first.
    if (!maintenanceBudget.owners(MaxProcesses)) { return ReclaimProgress::ScanPending; }
    struct VictimScan { u32 pid, pages; i16 priority; } scan{};
    for (auto& p : processes) {
      bool eligible = reclaimEligible(p);
#ifdef PAVONIS_SHELL_BRIDGE
      if (low && p.poolProbeProtected) { eligible = false; }
#endif
      if (!eligible) { continue; }
      u32 pages = p.space.residentPages + paging_user_table_count(p.space.pd) + 1 + p.kernelStackPages;
      if (low) {
        pages = p.space.lowUserPages + paging_user_table_count(p.space.pd) + 1;
        pages += p.lowStackPages;
      }
      if (!scan.pid || p.reclaimScore > scan.priority ||
          (p.reclaimScore == scan.priority && pages > scan.pages)) {
        scan.pid = p.pid; scan.pages = pages; scan.priority = p.reclaimScore;
      }
    }
    Process* victim = findProcess(scan.pid);
    if (!victim || victim == requester) { return ReclaimProgress::Exhausted; }
    if (!maintenanceBudget.owners(victim->threadCount)) { return ReclaimProgress::ScanPending; }
    maintenanceCommitted = true;
    victim->cleanup.reclaimLog = true;
    victim->cleanup.groupBarrier = victim->pid;
    victim->retire(PROCESS_KILLED, 0, 0, Process::TerminationSource::Reclaim);
    return ReclaimProgress::ScanPending;

  }

  void setEntryStack(u32 top) {
    tss.esp0 = top;
  }

}

#ifdef PAVONIS_SHELL_BRIDGE
// Clang/i386 inspection offsets only, not a C++ object serialization ABI.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
// Read-only host inspection metadata; no new syscall, mutable hook or traversal.
extern "C" const u32 task_thread_inspection[] = {
  1, sizeof(task::Thread), (u32)task::threads, task::GlobalThreads,
  __builtin_offsetof(task::Thread, process), __builtin_offsetof(task::Process, pid),
  __builtin_offsetof(task::Thread, kernelWait), __builtin_offsetof(task::Thread, deviceWaiting),
  __builtin_offsetof(task::Thread, state), __builtin_offsetof(task::Thread, tid)
};
#pragma clang diagnostic pop
#endif
