#ifndef PAVONIS_VFS_RECLAIM_H
#define PAVONIS_VFS_RECLAIM_H
#include "vfs.h"
#include "../mm/maintenance.h"
struct ObjectCleanup;
namespace vfs {
struct ReclaimJob;
struct FenceState { u32 pending; u64 generation; Status error; bool sealed; };
// Embedded in pre-reserved owner storage; must outlive every tracked task.
// No method allocates, sleeps, or touches a device.
class ReleaseFence {
  u32 pending_ = 0;
  u64 generation_ = 0;
  Status error_ = Status::Ok;
  bool sealed_ = false;
  void (*wake_)(void*) = nullptr;
  void* waiter_ = nullptr;
  friend class ReclaimSink;
  friend void complete_reclaim(ReclaimJob&, Status);
public:
  FenceState inspect() const;
  void seal();
  // Register only if the exact observed generation is still pending. False
  // requires rereading state, including the first error. Exactly one waiter.
  bool wait(u64 observed, void (*wake)(void*), void* context);
};
class ReclaimSink {
  ReleaseFence& fence_;
public:
  explicit ReclaimSink(ReleaseFence& fence) : fence_(fence) {}
  Status submit(ReclaimJob&); // Success transfers the prepared task to the queue.
};
void release(NodeRef&, ReclaimSink&);
void release(PathRef&, ReclaimSink&);
void release(Observation&, ReclaimSink&);
void release(Stage&, ReclaimSink&);
struct BackendCallContext {
  ReclaimSink& reclaim;
  // Borrowed only during the callback; prepare_reclaim takes its own pin.
  const MountRef* mount = nullptr;
  const MutationStamp* expected = nullptr;
  // Kernel catalog only. Match a pinned inode under the mutation lock.
  const NodeRef* retire = nullptr;
  bool sealPublication = false;
};
enum class ReclaimState : u32 { Empty, Prepared, Queued, Running };
enum class ReclaimDisposition : u32 { More, Done, Failed };
struct ReclaimProgress { ReclaimDisposition disposition; Status status; u32 needed = 0; };
struct ReclaimOps {
  ReclaimProgress (*step)(void*, ReclaimJob&, mm::MaintenanceBudget&);
  // Transfer remaining disk resources into PRE-RESERVED mount repair storage.
  void (*failed)(void*, ReclaimJob&, Status);
  // Fixed-size disposal after the mount pin and fence accounting are returned.
  void (*dispose)(ReclaimJob&);
  bool commit_after = false;
};
struct ReclaimJob {
  MountRef mount;
  const ReclaimOps* ops = nullptr;
  void* context = nullptr;
  u64 key = 0, cursor = 0;
  ReclaimState state = ReclaimState::Empty;
  ReleaseFence* fence = nullptr;
  ReclaimJob* next = nullptr;
};
Status prepare_reclaim(const MountRef&, const ReclaimOps&, void* context, u64 key, ReclaimJob&);
void cancel_reclaim(ReclaimJob&); // Only a prepared, never submitted task.
ReclaimJob* take_reclaim(); // Removes one runnable task; device waits aren't work.
bool reclaim_work();
#ifndef PAVONIS_VFS_HOST
// Boot starts one sleeping worker before any writable mount can submit work.
Status start_reclaim_worker();
#ifdef PAVONIS_SHELL_BRIDGE
void reclaim_selftest();
Status reclaim_test_hold(ObjectCleanup*); // nullptr releases the bounded test wait.
#endif
#endif
// IF=1 worker context only. Core owns the existing commit_mutex; the callback
// cannot enter VFS. A More result is requeued only after releasing that mutex.
ReclaimProgress run_reclaim_batch(const MountRef&, ReclaimJob&, mm::MaintenanceBudget&);
}
#endif
