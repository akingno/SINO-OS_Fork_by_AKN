#include "reclaim.h"
#include "internal.h"
#ifndef PAVONIS_VFS_HOST
#include "../sync/irq.h"
#include "../task/kernel_wait.h"
#include "../klog.h"
#include "../kernel.h"
#ifdef PAVONIS_SHELL_BRIDGE
#include "open_file.h"
#include "../object.h"
#include "../panic.h"
#endif
#endif
namespace vfs {
namespace {
#ifdef PAVONIS_VFS_HOST
struct Guard {};
#else
using Guard = sync::IrqGuard;
#endif
ReclaimJob* head;
ReclaimJob* tail;
#ifndef PAVONIS_VFS_HOST
task::WaitQueue ready{};
bool started;
mm::MaintenanceStats worker_stats{};
#endif
void queue(ReclaimJob& job) {
  job.next = nullptr; job.state = ReclaimState::Queued;
  if (tail) { tail->next = &job; } else { head = &job; }
  tail = &job;
#ifndef PAVONIS_VFS_HOST
  ready.notifyOne();
#endif
}
}
FenceState ReleaseFence::inspect() const {
  [[maybe_unused]] Guard guard;
  return {pending_, generation_, error_, sealed_};
}
void ReleaseFence::seal() {
  [[maybe_unused]] Guard guard; sealed_ = true;
}
bool ReleaseFence::wait(u64 observed, void (*wake)(void*), void* context) {
  [[maybe_unused]] Guard guard;
  if (!sealed_ || !pending_ || generation_ != observed || wake_ || !wake) { return false; }
  wake_ = wake; waiter_ = context; return true;
}
Status prepare_reclaim(const MountRef& mount, const ReclaimOps& ops, void* context, u64 key, ReclaimJob& job) {
  if (job.state != ReclaimState::Empty || job.mount.valid() || !ops.step || !ops.failed || !ops.dispose || !key) { return Status::Invalid; }
  Status s = retain(mount, job.mount); if (s != Status::Ok) { return s; }
  job.ops = &ops; job.context = context; job.key = key; job.cursor = 0;
  job.fence = nullptr; job.next = nullptr; job.state = ReclaimState::Prepared; return Status::Ok;
}
void cancel_reclaim(ReclaimJob& job) {
  if (job.state != ReclaimState::Prepared) { return; }
  release(job.mount); job.state = ReclaimState::Empty;
}
Status ReclaimSink::submit(ReclaimJob& job) {
  [[maybe_unused]] Guard guard;
  if (job.state != ReclaimState::Prepared || !job.mount.valid() || fence_.sealed_) { return Status::Invalid; }
  if (fence_.pending_ == ~0u || fence_.generation_ == ~0ull) { return Status::Limit; }
  ++fence_.pending_; job.fence = &fence_; queue(job); return Status::Ok;
}
bool reclaim_work() { [[maybe_unused]] Guard guard; return head != nullptr; }
ReclaimJob* take_reclaim() {
  [[maybe_unused]] Guard guard;
  ReclaimJob* job = head;
  if (job) { head = job->next; if (!head) { tail = nullptr; } job->next = nullptr; job->state = ReclaimState::Running; }
  return job;
}
void complete_reclaim(ReclaimJob& job, Status status) {
  void (*wake)(void*) = nullptr; void* context = nullptr;
  {
    [[maybe_unused]] Guard guard;
    ReleaseFence& f = *job.fence;
    if (f.error_ == Status::Ok && status != Status::Ok) { f.error_ = status; }
    --f.pending_; // Only a submitted task reaches this function, exactly once.
    if (f.generation_ != ~0ull) { ++f.generation_; }
    if (!f.pending_) { wake = f.wake_; context = f.waiter_; f.wake_ = nullptr; f.waiter_ = nullptr; }
    job.fence = nullptr; job.state = ReclaimState::Empty;
  }
  release(job.mount);
  auto dispose = job.ops->dispose; dispose(job);
  if (wake) { wake(context); }
}
ReclaimProgress run_reclaim_batch(const MountRef& ref, ReclaimJob& job, mm::MaintenanceBudget& budget) {
  using namespace detail;
  Mount* mount = Access::get(ref);
  if (!mount || mount != Access::get(job.mount) || job.state != ReclaimState::Running) { return {ReclaimDisposition::Failed, Status::Invalid}; }
  if (!budget.take(mm::MaintenanceWork::Validate)) {
    [[maybe_unused]] Guard guard; queue(job); return {ReclaimDisposition::More, Status::Ok};
  }
  // Task ownership has already transferred; cancellation cannot discard it.
  mount->commit_mutex.lock(false);
  const u32 before = budget.used;
  ReclaimProgress result = job.ops->step(job.context, job, budget);
  if ((result.disposition == ReclaimDisposition::More && result.status != Status::Ok) ||
      (result.disposition == ReclaimDisposition::More && budget.used == before &&
       (!result.needed || result.needed >= mm::MaintenanceBudget::Turn || budget.available(result.needed))) ||
      (result.disposition == ReclaimDisposition::Done && result.status != Status::Ok) ||
      (result.disposition == ReclaimDisposition::Failed && result.status == Status::Ok) ||
      (result.disposition != ReclaimDisposition::More && result.disposition != ReclaimDisposition::Done && result.disposition != ReclaimDisposition::Failed)) {
    result = {ReclaimDisposition::Failed, Status::Corrupt};
  }
  if (result.disposition == ReclaimDisposition::Failed) { job.ops->failed(job.context, job, result.status); }
  mount->commit_mutex.unlock();
  if (result.disposition == ReclaimDisposition::Done && job.ops->commit_after) {
    // Re-enter only after releasing the batch's lock. Keep the task's mount
    // and completion fence until the final durability check has finished.
    mount->commit_mutex.lock(false);
    Status s = mount->ops->commit ? mount->ops->commit(mount->context).status : Status::NotSupported;
    if (s != Status::Ok) {
      result = {ReclaimDisposition::Failed, s};
      job.ops->failed(job.context, job, s);
    }
    mount->commit_mutex.unlock();
  }
  if (result.disposition == ReclaimDisposition::More) { [[maybe_unused]] Guard guard; queue(job); }
  else { complete_reclaim(job, result.status); }
  return result;
}
#ifndef PAVONIS_VFS_HOST
namespace {
void reclaim_thread() {
  pr_debug("VFS reclaim worker ready\n");
  for (;;) {
    // Observe before inspecting the queue; enqueue between the two operations
    // changes the epoch, so an empty-queue sleep cannot miss its notification.
    const u32 observed = ready.epoch();
    ReclaimJob* job = take_reclaim();
    if (!job) { ready.wait(observed); continue; }
    mm::MaintenanceBudget budget{}; budget.begin(worker_stats); budget.turn();
    run_reclaim_batch(job->mount, *job, budget);
    budget.finish();
    // Device waits permit other dispatches; do not add a fixed tick per batch.
  }
}
}
Status start_reclaim_worker() {
  if (started) { return Status::Ok; }
  int result = task::startKernel(reclaim_thread);
  if (result < 0) { return static_cast<Status>(result); }
  started = true; return Status::Ok;
}
#ifdef PAVONIS_SHELL_BRIDGE
namespace {
struct ReclaimTest {
  ReclaimJob job;
  u32 pins = 0, steps = 0, disposed = 0, failed = 0;
  bool fail = false;
};
void reclaim_test_check(bool condition) { if (!condition) { panic("VFS reclaim selftest", 0, 0); } }
BackendStat reclaim_test_stat(u64 key) {
  BackendStat stat{}; stat.kind = key == 1 ? NodeKind::Directory : NodeKind::Regular; stat.links = 1; return stat;
}
Status reclaim_test_root(void*, u64& key) { key = 1; return Status::Ok; }
Status reclaim_test_load(void* context, u64 key, BackendStat& stat) {
  if (key != 1 && key != 2) { return Status::NotFound; }
  ++static_cast<ReclaimTest*>(context)->pins; stat = reclaim_test_stat(key); return Status::Ok;
}
Status reclaim_test_get(void*, u64 key, BackendStat& stat) { stat = reclaim_test_stat(key); return Status::Ok; }
Status reclaim_test_lookup(void*, u64, Name, u64& key) { key = 2; return Status::Ok; }
void reclaim_test_forget(void* context, u64 key, ReclaimSink& sink) {
  auto& test = *static_cast<ReclaimTest*>(context);
  reclaim_test_check(test.pins != 0); --test.pins;
  if (key == 2) { reclaim_test_check(sink.submit(test.job) == Status::Ok); }
}
ReclaimProgress reclaim_test_step(void* context, ReclaimJob& job, mm::MaintenanceBudget& budget) {
  auto& test = *static_cast<ReclaimTest*>(context);
  reclaim_test_check(detail::Access::get(job.mount)->commit_mutex.owned());
  reclaim_test_check(budget.take(mm::MaintenanceWork::Validate));
  if (++test.steps == 1) {
    task::WaitQueue delay{}; delay.wait(delay.epoch(), ticks + 2);
    return {ReclaimDisposition::More, Status::Ok};
  }
  return test.fail ? ReclaimProgress{ReclaimDisposition::Failed, Status::Io} : ReclaimProgress{ReclaimDisposition::Done, Status::Ok};
}
void reclaim_test_failed(void* context, ReclaimJob&, Status error) {
  reclaim_test_check(error == Status::Io); ++static_cast<ReclaimTest*>(context)->failed;
}
void reclaim_test_dispose(ReclaimJob& job) { ++static_cast<ReclaimTest*>(job.context)->disposed; }
ReclaimTest held_test;
MountRef held_mount;
task::WaitQueue held_ready;
bool held;
ReclaimProgress reclaim_test_hold_step(void*, ReclaimJob&, mm::MaintenanceBudget& budget) {
  budget.take(mm::MaintenanceWork::Validate);
  const u32 deadline = ticks + 3000;
  pr_debug("CLEANUP DISK WAIT\n");
  while (held && (i32)(ticks - deadline) < 0) {
    const u32 epoch = held_ready.epoch();
    if (held) { held_ready.wait(epoch, deadline); }
  }
  held = false;
  return {ReclaimDisposition::Done, Status::Ok};
}
void reclaim_test_hold_dispose(ReclaimJob&) {
  reclaim_test_check(unregister_backend(held_mount) == Status::Ok);
  pr_debug("CLEANUP DISK DONE\n");
}
void reclaim_test_case(bool fail) {
  ReclaimTest test; test.fail = fail;
  BackendOps ops{}; ops.root = reclaim_test_root; ops.load = reclaim_test_load;
  ops.forget = reclaim_test_forget; ops.stat = reclaim_test_get; ops.lookup = reclaim_test_lookup;
  const ReclaimOps cleanup_ops{reclaim_test_step, reclaim_test_failed, reclaim_test_dispose};
  MountRef mount; NodeRef directory, node;
  reclaim_test_check(register_backend(ops, &test, false, mount) == Status::Ok);
  reclaim_test_check(root(mount, directory) == Status::Ok);
  reclaim_test_check(lookup(directory, {"file", 4}, node) == Status::Ok);
  reclaim_test_check(prepare_reclaim(mount, cleanup_ops, &test, 2, test.job) == Status::Ok);
  OpenFile* file = nullptr; OpenCleanup cleanup; ReservedOpen reserved;
  reclaim_test_check(allocate_open_file(BindingKind::File, FS_READ, cleanup, {}, file) == Status::Ok);
  reclaim_test_check(open_file_reservation(*file, 1, reserved) == Status::Ok);
  reclaim_test_check(retain(node, *reserved.file) == Status::Ok && publish_open_file(*file));
  release(node); release(directory);
  ObjectCleanup owner{};
  int object = object_new(ObjType::FILE, (int)file);
  reclaim_test_check(object >= 0);
  { ObjectReleaseScope scope(&owner, nullptr); object_unref(object); }
  // No writable disk fixture is involved: this tests the actual Object queue,
  // worker thread and sleeping callback, not ext2's on-disk reclaim algorithm.
  reclaim_test_check(owner.pending == 1 && !object_cleanup_work() && !test.disposed);
  int other = object_new(ObjType::EVENT, 0);
  reclaim_test_check(other >= 0 && other != object); object_unref(other);
  task::WaitQueue delay{}; const u32 deadline = ticks + 1000;
  while (owner.pending) {
    reclaim_test_check((i32)(ticks - deadline) < 0);
    delay.wait(delay.epoch(), ticks + 1);
  }
  reclaim_test_check(test.steps == 2 && test.disposed == 1 && test.failed == (fail ? 1u : 0u));
  reclaim_test_check(!test.pins && !reclaim_work());
  for (u32 early = 0; early < 2; ++early) {
    test.steps = test.disposed = test.failed = 0;
    ReleaseFence* fence = nullptr;
    reclaim_test_check(object_reserve_reclaim(&owner, fence) == Status::Ok && owner.pending == 1);
    reclaim_test_check(prepare_reclaim(mount, cleanup_ops, &test, 2, test.job) == Status::Ok);
    ReclaimSink sink(*fence); reclaim_test_check(sink.submit(test.job) == Status::Ok);
    if (early) {
      while (!test.disposed) { delay.wait(delay.epoch(), ticks + 1); }
      reclaim_test_check(owner.pending == 1); // Request still owns its reserved completion.
    }
    object_finish_reclaim(fence);
    mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
    object_cleanup_step(budget);
    reclaim_test_check(!object_cleanup_work());
    if (!early) { reclaim_test_check(owner.pending == 1); }
    while (owner.pending) {
      reclaim_test_check((i32)(ticks - deadline) < 0);
      delay.wait(delay.epoch(), ticks + 1);
    }
    reclaim_test_check(test.disposed == 1 && test.failed == (fail ? 1u : 0u));
  }
  reclaim_test_check(unregister_backend(mount) == Status::Ok);
}
}
void reclaim_selftest() {
  reclaim_test_case(false); reclaim_test_case(true);
  pr_debug("VFS reclaim Object waiting/sleep/failure self-check passed\n");
}
Status reclaim_test_hold(ObjectCleanup* owner) {
  if (!owner) { held = false; held_ready.notifyAll(); return Status::Ok; }
  if (held_mount.valid()) { return Status::Busy; }
  static const BackendOps ops = [] {
    BackendOps value{}; value.root = reclaim_test_root; value.load = reclaim_test_load;
    value.stat = reclaim_test_get; value.forget = reclaim_test_forget; return value;
  }();
  static const ReclaimOps cleanup_ops{reclaim_test_hold_step, reclaim_test_failed, reclaim_test_hold_dispose};
  ReleaseFence* fence = nullptr;
  Status s = object_reserve_reclaim(owner, fence);
  if (s != Status::Ok) { return s; }
  s = register_backend(ops, &held_test, false, held_mount);
  if (s == Status::Ok) { s = prepare_reclaim(held_mount, cleanup_ops, &held_test, 2, held_test.job); }
  if (s == Status::Ok) {
    held = true; ReclaimSink sink(*fence); s = sink.submit(held_test.job);
  }
  if (s != Status::Ok) {
    held = false; cancel_reclaim(held_test.job);
    if (held_mount.valid()) { unregister_backend(held_mount); }
  }
  object_finish_reclaim(fence); return s;
}
#endif
#endif
}
