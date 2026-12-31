#ifndef PAVONIS_TASK_INTERNAL_H
#define PAVONIS_TASK_INTERNAL_H
#include "task.h"
#if PAVONIS_REMOTE
#include "../vfs/vfs.h"
#endif
#include "../mm/paging.h"
#include "kernel_stack.h"
#include "limits.h"
#include "schedule.h"
#include "collections.h"
#include "feedback.h"
#include "wait.h"
#include "kernel_wait.h"
#include "../terminal.h"
#include "../mm/maintenance.h"
#include "../mm/address_space.h"

namespace mm { struct VmaNode; }

// 仅 task 实现使用；其他子系统通过 task.h 的窄接口访问。
namespace task {
static_assert(GlobalThreads < (1u << ThreadSlotBits), "TID reserves slot zero");
inline constexpr u32 UserStackBytes = 16384u;
inline constexpr u32 UserStackGuardBytes = USER_STACK_GUARD_BYTES;


struct UserFrame {
  Frame frame;
  u32 useresp, ss;
};
static_assert(sizeof(UserFrame) == 60, "Ring 3 trap frame size");
static_assert(__builtin_offsetof(UserFrame, useresp) == 52, "iret user ESP offset");
static_assert(__builtin_offsetof(Frame, cs) == 44, "interrupt_common CS offset");

enum class SleepResult : u8 { Woken, Timeout, Closed, Terminated };
enum class SleepClass : u8 { Interruptible, Uninterruptible };
enum class ThreadState : int { UNUSED, READY, RUNNING, SLEEPING, BLOCKED, EXITED };
struct Process;
using UserPageStatus = mm::UserPageStatus;
enum class MemoryKind : u8 { None, Page };
// Only Low/Data have recovery queues. Non-page failures never enter reclaim.
enum class MemoryDomain : u8 { Low, Data, Address, Quota, Metadata, Admission };
struct MemoryRequest : mm::PageReservation {
  MemoryKind kind;
  MemoryDomain domain;
  UserPageStatus failure;
  bool write, failed, recovering, recheck, servicing;
  u32 page, pid;
  mm::AddressSpace* space;
  u64 lifetime;
  u32 attempts, work, lowEpoch, highEpoch;
  bool active() const { return kind != MemoryKind::None; }
};

struct Thread;
// Observation links do not schedule a thread or retain an object reference.
struct MemoryWatch {
  QueueLink<MemoryWatch> link;
  Thread* thread;
  QueueLink<MemoryWatch>& queueLink() { return link; }
};
struct HandleWatch {
  QueueLink<HandleWatch> link;
  Thread* thread;
  u32 handle;
  int result;
  QueueLink<HandleWatch>& queueLink() { return link; }
};
// 32-bit protected-mode FNSAVE image. Keep the hardware format private.
struct X87State {
  u32 control, status, tags, ip, opcodeSelector, data, dataSelector;
  unsigned char registers[80];
};
static_assert(sizeof(X87State) == 108);
struct Thread {
  X87State x87;
  bool usedX87;
  void (*kernelEntry)();
  WaitQueue* kernelWait;
  Thread* waitPrevious;
  Thread* waitNext;
  u32 heldLocks;
  u64 sliceRemaining, runCycles;
  Feedback feedback;
  u64 queuedEpoch;
  u32 readyLane;
  ThreadState state;
  u32 waitObject;
  u32 waitGeneration;
  bool waitNotified;
  WaitReason waitOp;
  u32 waitDeadline;
  int waitTimed;
  union {
    u32 waitPipeMinimum;
    TerminalRequest waitTerminal;
    ConsoleWaitRequest waitConsole;
  };
  KernelStack kernelStack;
  u32 context;
  bool switchRequested, firstDispatch, inKernel, deferMemory;
  int waitResult;
  SleepClass sleepClass;
  u32 sleepEpoch;
#ifdef PAVONIS_SHELL_BRIDGE
  bool overflowProbe, irqProbe;
#endif
  MemoryRequest memory;
  MemoryWatch memoryWatch;
  HandleWatch handleWatches[2]; // ConsoleWait observes control and root Shell.
  QueueLink<Thread> schedLink;
  TimerNode timer;
  Process* process;
  u32 index;
  u32 stackTop;
  u32 tid, stackBytes;
  bool joinable, deviceWaiting;
  Thread *processPrevious, *processNext;
  int exitCode;
  Thread* joiner;
  Thread* joinTarget;

  QueueLink<Thread>& queueLink() { return schedLink; }
  WaitKey waitKey() const { return {waitObject, waitGeneration, waitOp}; }
  int prepare();
  void initialize(u32 entry, u32 top, u32 initialBytes = 0, bool canJoin = false);
  void releaseJoinClaim();
  void dropJoinRecord();
  void block(u32 object, WaitReason op, u32 timeout, u32 handle = 0);
  void reblock();
  void sleep(u32 delay);
  void cancel(bool pass = true);
  void finishWait(int result);
  int waitExpired(u32 now) const;
};
static_assert(__is_trivially_copyable(Thread), "thread state needs no runtime construction");

enum class ReclaimClass : i16 {
  System = -1000, Service = -800, Foreground = 0, InteractiveBackground = 200,
  Background = 400
};
enum class ProcessLife : u8 { Empty, Building, Live, Terminating, Cleaning };
enum class CleanupPhase : u8 { None, Group, Transaction, Threads, Handles, Interactive, Vmas, Allocations, Paging, Objects, Family, Publish, Final };
using TransactionPhase = mm::TransactionPhase;
struct CleanupCursor {
  CleanupPhase phase;
  u32 slot, expectedLow, initialPages, groupBarrier;
  mm::VmaNode* node;
  PagingReleaseCursor pages;
  ObjectCleanup objects;
  bool reclaimLog;
  u32 lowBefore, highBefore, freeBefore;
  u32 releasedLow, releasedHigh;
};
struct Process {
#ifdef PAVONIS_SHELL_BRIDGE
  bool stopProbe, stopOnPublish;
  const char* testReadyMarker;
#endif
  terminal::ControlIdentity consoleCompletion;
  u32 pid, caps;
  ProcessLife life;
  CleanupCursor cleanup;
  mm::AddressSpace space;
  IntrusiveQueue<Thread> gated, parked;
  bool jobStopped; // Group state mirrored for constant-time user return checks.
  bool rangeAdmissionYield;
  u32 group_id;
  int code;
  struct ThreadList {
    Thread* first;
    struct Iterator {
      Thread* value;
      Thread& operator*() const { return *value; }
      Iterator& operator++() { value = value->processNext; return *this; }
      bool operator!=(Iterator other) const { return value != other.value; }
    };
    Iterator begin() const { return {first}; }
    Iterator end() const { return {nullptr}; }
  } thread;
  Thread* mainThread;
  u32 threadCount, memoryWaiters, lowStackPages, kernelStackPages, deviceWaiters, retiredAt;
  HandleTable handles;
  char name[32];
  u32 policy;
  bool workspace_frontend;
  u32 completion_object;
  u32 reason, fault_vector, completionDetail, faultEip, codeEnd;
  enum class TerminationSource : u8 { None, Input, Session, Reclaim, Manager };
  TerminationSource terminationSource;
  u32 directory;
  vfs::WorkingDirectory* cwd;
#if PAVONIS_REMOTE
  vfs::NodeRef installedImage;
#endif
  u32 parentPid, sessionManager, sessionId, startedTick;
  CalendarTime started;
  u64 retiredCycles, childCycles, userSamples, kernelSamples;
  i16 reclaimScore;
  SchedulingClass schedulingClass;
  bool reclaimPeer;
#ifdef PAVONIS_SHELL_BRIDGE
  bool poolProbeProtected, stackProbe, reclaimHarness;
  u8 cacheAdmissionProbe;
#endif
  QueueLink<Process> reapLink;
  TimerNode timer;
  QueueLink<Process>& queueLink() { return reapLink; }
  void retire(u32 why, int result, u32 vector = 0, TerminationSource source = TerminationSource::None);
};
static_assert(__is_trivially_copyable(Process), "released process slots can be zeroed");

extern Process processes[MaxProcesses];
extern Process kernelProcess;
extern Process* current;
extern int currentThread;
extern Thread* threads[GlobalThreads];
extern u32 terminatingDeviceWaits;
int reserveThread(Process& owner, Thread*& result);
void publishThread(Thread& thread);
void releaseThreadStack(Thread& thread);
void releaseThread(Thread& thread);
Thread* lookupThread(u32 tid);
void threadPublished(Thread& thread);
void reapAndExpireRuns();
void serviceCleanup();
void serviceTransactions();
bool transactionWork();
void abandonProcess(Process& process);
void queueReap(Process& process);
void openAccess(Process& process);
void parkAccess(Thread& thread);
void parkJob(Thread& thread);
bool accessClosed(const Process& process);
void revokeReclaim(Process& process);
enum class ReclaimScope : u8 { Global, Low, High };
enum class ReclaimProgress : u8 { Exhausted, ScanPending, Released };
ReclaimProgress reclaimLowest(ReclaimScope scope, Process* requester = nullptr);
ReclaimProgress purgeOneRegion(ReclaimScope scope);
extern mm::MaintenanceBudget maintenanceBudget;
extern bool maintenanceCommitted;
Process* findProcess(u32 pid);
bool canPurge(const mm::VmaNode& region);
void refreshReclaim(Process& process, mm::VmaNode& region);
void forgetReclaim(Process& process, mm::VmaNode& region);
void refreshLowReclaim(Process& process);
ReclaimProgress selectPurge(ReclaimScope scope, Process*& process, mm::VmaNode*& region);
Process* lowReclaimFirst();
u32 lowReclaimCount();
u32 lowReclaimEpoch();
void rotateLowReclaim(Process& process);
void requestPurge();
extern u32 terminatingProcesses;
void initScheduler();
void waitSelfTest();
void enqueueReady(Thread& thread);
void enqueueKernelReady(Thread& thread);
bool schedulerPreempt();
bool urgentReady();
bool cooperate();
void schedulerBoost(u32 now);
void prepareSchedule(Thread&);
u32 effectiveRank(const Thread&);
void chargeSchedule(Thread&, u64 used);
extern u64 scheduleEpoch;
Thread* takeReady();
u32 readyCount();
bool timersDue(u32 now);
void armTimer(TimerNode& timer, u32 deadline, TimerKind kind, void* target);
void disarmTimer(TimerNode& timer);
void expireTimers(u32 now, mm::MaintenanceBudget* budget = nullptr);
bool queuedWork(u32 now);
bool cleanupWork();
Process* takeReap();
void detachProcess(Process& process);
void setEntryStack(u32 top);
void leave();
SleepResult suspendCurrent(SleepClass kind = SleepClass::Interruptible);
bool consumeWake(Thread& thread);
void finishTermination(Process& process);
int waitCondition(Thread* thread, Frame* frame);
void cancelMemory(Thread& thread);
void noteMemoryFailure(u32 page, bool write, UserPageStatus status);
UserPageStatus recoverUserPage(u32 page, bool write, UserPageStatus status);
void observeMemoryWait(Thread& thread);
void forgetMemoryWait(Thread& thread);
void recheckMemoryWait(Thread& thread);
void serviceMemory();
bool memoryHasWork();
ReclaimProgress recoverMemoryResource(MemoryDomain domain, Process* requester);
u32 dispatchSyscall(Frame* frame);
int joinResult(Thread& caller, Frame& frame);
extern "C" void task_switch(u32* savedEsp, u32 nextEsp);
extern "C" void task_thread_entry();

// 仅供薄 C ABI 桥接与 task 内部调用。
void init();
int launchConsole();
void completionRelease(int a0);
void pipeWake(const Object* a0);
#ifdef PAVONIS_SHELL_BRIDGE
int launch(const char * a0, u32 a1);
int launchArgs(const char * a0, u32 a1, const char * a2);
int launchStrict(const char * a0, const char * a1);
int runResult(HandleTable& a0, u32 a1, RunResult * a2);
int runStart(HandleTable&, const RunSpec*, u32, u32);
int runRead(HandleTable& a0, u32 a1, u32 a2, void * a3, u32 a4);
int cancelOwned(HandleTable& a0, u32 a1);
void runLimits(RunLimits * a0);
int list(ProcessSnapshot * a0, u32 a1);
int kill(u32 a0);
#endif
int alive(u32 a0);
int interrupt(Frame * a0);
void tick(Frame* frame);
UserPageStatus resolveUserPage(Process& process, u32 page, bool write, bool populate = true);
}
#endif
