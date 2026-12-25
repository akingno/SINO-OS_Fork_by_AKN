#include "range-support.h"
#include "synchronization.h"
#include "../../../src32/vfs/open_file.h"
#include "../../../src32/vfs/reclaim.h"
namespace {
struct Work {
  u32 steps = 0, disposed = 0, repaired = 0, woke = 0;
  bool fail = false, yield = false, wait_budget = false;
  u32* active = nullptr;
};
ReclaimProgress step(void* context, ReclaimJob& job, mm::MaintenanceBudget& budget) {
  auto& w = *static_cast<Work*>(context);
  assert(Access::get(job.mount)->commit_mutex.owned());
  if (w.wait_budget && !budget.available(3)) { return {ReclaimDisposition::More, Status::Ok, 3}; }
  assert(budget.take(mm::MaintenanceWork::Reference)); ++w.steps; ++job.cursor;
  if (w.active) { assert(!(*w.active)++); }
  if (w.yield) { host_sync::yield(); }
  if (w.active) { --*w.active; }
  if (w.fail) { return {ReclaimDisposition::Failed, Status::Io}; }
  return {w.steps < 2 ? ReclaimDisposition::More : ReclaimDisposition::Done, Status::Ok};
}
void failed(void* context, ReclaimJob& job, Status error) {
  assert(error == Status::Io && job.mount.valid()); ++static_cast<Work*>(context)->repaired;
}
void dispose(ReclaimJob& job) { assert(!job.mount.valid()); ++static_cast<Work*>(job.context)->disposed; }
void wake(void* context) { ++static_cast<Work*>(context)->woke; }
const ReclaimOps ops{step,failed,dispose};
void run_one() {
  auto* job = take_reclaim(); assert(job);
  mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
  run_reclaim_batch(job->mount,*job,budget);
}
void ownership() {
  Fixture f; Work w; ReclaimJob job; ReleaseFence fence; ReclaimSink sink(fence);
  const u32 refs = Access::get(f.backend.mount)->refs.value;
  OK(prepare_reclaim(f.backend.mount,ops,&w,9,job)); assert(Access::get(f.backend.mount)->refs.value == refs+1);
  cancel_reclaim(job); assert(Access::get(f.backend.mount)->refs.value == refs);
  OK(prepare_reclaim(f.backend.mount,ops,&w,9,job)); OK(sink.submit(job));
  EXPECT(sink.submit(job),Status::Invalid); fence.seal(); assert(fence.wait(fence.inspect().generation,wake,&w));
  run_one(); assert(w.steps==1 && !w.woke && reclaim_work());
  run_one(); assert(w.steps==2 && w.disposed==1 && w.woke==1 && !reclaim_work());
  assert(!fence.inspect().pending && fence.inspect().error==Status::Ok);
  assert(Access::get(f.backend.mount)->refs.value==refs);
  OK(prepare_reclaim(f.backend.mount,ops,&w,9,job)); EXPECT(sink.submit(job),Status::Invalid); cancel_reclaim(job);
}
void completion_race() {
  Fixture f; Work w; ReleaseFence fence; ReclaimSink sink(fence); ReclaimJob a,b;
  OK(prepare_reclaim(f.backend.mount,ops,&w,2,a)); OK(prepare_reclaim(f.backend.mount,ops,&w,3,b));
  OK(sink.submit(a)); OK(sink.submit(b)); fence.seal(); const auto before=fence.inspect();
  run_one(); run_one(); // b completes; a is queued again.
  assert(!fence.wait(before.generation,wake,&w));
  assert(fence.wait(fence.inspect().generation,wake,&w)); run_one(); assert(w.woke==1 && w.disposed==2);
  assert(!fence.wait(fence.inspect().generation,wake,&w));
}
void failure_budget() {
  Fixture f; Work w; w.wait_budget=true; ReleaseFence fence; ReclaimSink sink(fence); ReclaimJob job;
  OK(prepare_reclaim(f.backend.mount,ops,&w,2,job)); OK(sink.submit(job)); fence.seal();
  mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
  while(budget.available(2)) { budget.take(mm::MaintenanceWork::Validate); }
  assert(take_reclaim()==&job); auto r=run_reclaim_batch(job.mount,job,budget);
  assert(r.disposition==ReclaimDisposition::More && !w.steps && reclaim_work());
  w.fail=true; assert(fence.wait(fence.inspect().generation,wake,&w)); run_one();
  assert(w.repaired==1 && w.disposed==1 && w.woke==1 && fence.inspect().error==Status::Io && !reclaim_work());
}
struct Concurrent { Fixture* f; u32* active; Status status = Status::Invalid; };
void worker(void*) { run_one(); }
void commit_call(void* context) { auto& c=*static_cast<Concurrent*>(context); u64 sequence=0;c.status=commit(c.f->root.node,sequence); }
u32* active_commit;
CommitResult commit_backend(void* context) { assert(!*active_commit); return Script::commit(context); }
void volume_domain() {
  Fixture f; Work w; ReclaimJob job; ReleaseFence fence; ReclaimSink sink(fence); u32 active=0;
  w.active=&active; w.yield=true; active_commit=&active; f.backend.ops.commit=commit_backend;
  OK(prepare_reclaim(f.backend.mount,ops,&w,2,job)); OK(sink.submit(job)); fence.seal();
  Concurrent c{&f,&active}; host_sync::spawn(worker,nullptr);host_sync::spawn(commit_call,&c);host_sync::run();
  OK(c.status); assert(host_sync::blocked() && reclaim_work());host_sync::reset(); w.yield=false;run_one();
  assert(!reclaim_work() && w.disposed==1);
}
ReclaimJob* last_job;
void last_forget(void* context, u64 key, ReclaimSink& sink) {
  Script::forget(context,key,sink);
  auto& inode=static_cast<Script*>(context)->inode(key);
  if (!inode.pins && !inode.attrs.links) { OK(sink.submit(*last_job)); }
}
void last_reference() {
  Fixture f; Work w; ReclaimJob job; last_job=&job; f.backend.ops.forget=last_forget;
  const auto key=f.backend.script.add(1,"unlinked"); PathRef path;
  OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/unlinked",9},path));
  OpenFile* file=nullptr; OpenCleanup cleanup; ReservedOpen slot;
  OK(allocate_open_file(BindingKind::File,1,cleanup,{},file)); OK(open_file_reservation(*file,1,slot));
  OK(retain(path.node,*slot.file)); assert(publish_open_file(*file));
  OK(prepare_reclaim(f.backend.mount,ops,&w,key,job)); f.backend.script.inode(key).attrs.links=0;
  release(path); assert(!reclaim_work());
  mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
  Status error; u32 cursor=0; ReleaseFence* waiting=nullptr;
  assert(!release_open_file_step(file,cursor,budget,error,&waiting));
  assert(file && waiting && waiting->inspect().pending==1 && reclaim_work());
  const u32 used=budget.used;
  assert(!release_open_file_step(file,cursor,budget,error,&waiting) && budget.used==used);
  assert(waiting->wait(waiting->inspect().generation,wake,&w)); run_one();run_one();
  assert(w.woke==1); budget.turn(); assert(release_open_file_step(file,cursor,budget,error,&waiting));
  assert(!file && !waiting && error==Status::Ok);
}

}
int main() {
  ownership(); assert(!allocations); std::puts("PASS vfs.reclaim.ownership");
  completion_race(); assert(!allocations); std::puts("PASS vfs.reclaim.completion-race");
  failure_budget(); assert(!allocations); std::puts("PASS vfs.reclaim.failure-budget");
  volume_domain(); assert(!allocations); std::puts("PASS vfs.reclaim.volume-domain");
  last_reference(); assert(!allocations); std::puts("PASS vfs.reclaim.last-reference");
}
