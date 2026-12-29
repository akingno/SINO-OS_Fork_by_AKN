#ifndef PAVONIS_VFS_BACKEND_H
#define PAVONIS_VFS_BACKEND_H
#include "vfs.h"
#include "reclaim.h"

// Backend implementers only. Loaders and the object/ABI layer use vfs.h.
// Except forget, callbacks may sleep in IF=1 thread context. They must not
// re-enter VFS locking operations. Core lock order: Stage -> volume -> nodes
// (instance order) -> backend -> device channel. Backend waits after any effect
// must be uninterruptible; cancellation must never masquerade as device failure.
// Commit does not own node locks: reads may proceed while it persists the volume.
// Successful load owns one pin; failure releases its partial state. forget
// must never sleep, allocate or access devices, even when called under locks.
namespace vfs {
struct BackendStat {
  NodeKind kind;
  u64 size;
  u32 uid, gid, mode, links;
  u64 access_time, modify_time, change_time;
  u64 allocated_bytes; // Actual backend allocation, independent of logical size.
};
struct DirectoryProgress;
// The core owns the page and its continuation. Stop on the first false and
// return Ok; on a backend failure, return the error at the uncompleted position.
class DirectorySink {
  enum class Stop : u32 { None, End, PageFull, ScanSpent, Corrupt };
  u8* data_;
  u64 cursor_;
  u32 capacity_, used_ = 0, count_ = 0, remaining_scan_ = IoMax;
  Stop stop_ = Stop::None;

  DirectorySink(void* data, u32 capacity, u64 cursor)
      : data_(static_cast<u8*>(data)), cursor_(cursor), capacity_(capacity) {}
  bool stop(Stop reason) { stop_ = reason; return false; }
  friend Status read_directory(const NodeRef&, u64, void*, u32, DirectoryProgress&);
public:
  DirectorySink(const DirectorySink&) = delete;
  DirectorySink& operator=(const DirectorySink&) = delete;
  // Charge the full block size before reading directory data.
  bool scan(u32 bytes);
  // Name bytes are borrowed only for the duration of emit().
  bool emit(u64 object_key, u64 next_cookie, NodeKind, Name);
  bool skip(u64 next_cookie);
  void end();
};
// Errors and effects are independent. In particular an I/O error after a
// visible mutation must not pretend the old RAM state was restored.
struct MutationResult { Status status; bool changed; };
// changed also covers effects before an error with zero delivered bytes (for
// example a partially completed metadata update). It is not inferred from EOF.
enum class WriteIntent : u32 { Positioned, Append };
enum class PublishBinding : u32 { NotPublished, Published };
struct PublishResult { Status status; PublishBinding binding; bool effects; };
struct WriteResult { Status status; u32 bytes; bool changed; };
struct CommitResult { Status status; u64 sequence; };
// Success transfers one backend pin, equivalent to load(), without another
// allocation/read. Failure transfers no pin. A fresh key cannot alias a live
// inode, and forget() must already have storage for any deferred cleanup.
struct CreatedNode { u64 key; BackendStat stat; };
struct BackendOps {
  // Keys are volume-local, nonzero, and never names or memory addresses.
  Status (*root)(void*, u64& key);
  // load runs once per live node, may allocate/read, and rolls back on failure.
  // A successful load pins the backing inode/key even after its last unlink.
  Status (*load)(void*, u64 key, BackendStat&);
  // Paired with load. MUST NOT allocate, block, or access a device. If disk
  // cleanup is needed, load/mutation must already supply an intrusive task.
  void (*forget)(void*, u64 key, ReclaimSink&);
  Status (*stat)(void*, u64 key, BackendStat&);
  // lookup returns a borrowed key; VFS acquires/shares the live node.
  Status (*lookup)(void*, u64 parent, Name, u64& key);
  // Walk from cookie, reading a block once for all its records. Report entries
  // and safely skipped ranges in cookie order, or call end() at EOF. Revalidate
  // a potentially stale cookie in the backend and return Again if unsafe.
  Status (*iterate)(void*, u64 directory, u64 cookie, DirectorySink&);
  IoResult (*read_at)(void*, u64 key, u64 offset, void*, u32 bytes);

  // Provisional backend shapes, not a wire ABI. All names have resolved parents.
  // Caller reserves output objects and change tickets before any side effect.
  // create is exclusive; rename never overwrites. remove's kind is explicit.
  MutationResult (*create)(void*, u64 parent, Name, NodeKind, CreatedNode&, BackendCallContext&);
  MutationResult (*remove)(void*, u64 parent, Name, NodeKind, BackendCallContext&);
  MutationResult (*rename)(void*, u64 source_parent, Name, u64 target_parent, Name, BackendCallContext&);
  WriteResult (*write_at)(void*, u64 key, u64 offset, const void*, u32 bytes, WriteIntent, BackendCallContext&);
  MutationResult (*truncate)(void*, u64 key, u64 length, BackendCallContext&);
  // observed_key=0 means absent. Check unsupported extended metadata through
  // this key before creating an empty unlinked inode with the supplied attrs.
  Status (*stage)(void*, u64 parent, u64 observed_key, const BackendStat& attrs, CreatedNode&, BackendCallContext&);
  // VFS rechecks the observation immediately before this synchronous call.
  // Replace the name with the staged inode; retain old inodes for links/readers.
  // effects invalidates observations independently of the binding. Published
  // is fixed before the first binding write, even when that write fails.
  PublishResult (*publish)(void*, u64 parent, Name, u64 private_key, BackendCallContext&);
  // Commit makes all preceding mutations on this volume durable and returns
  // a nonzero confirmation sequence. A device write failure must prevent later
  // successful confirmation for this mount.
  CommitResult (*commit)(void*);
  // Actual directory parent in this volume, not VFS mount traversal. Directory
  // hard links are unsupported. Never reparse a full path to obtain this key.
  Status (*parent)(void*, u64 directory, u64& parent_key);
};
constexpr u32 MountCapacity = 16;
// Operations/context must outlive registration; a mount owns the registry ref.
// No dynamic unmount syscall. unregister_backend is for unattached boot rollback
// and isolated backend tests, and rejects every other live reference.
// Read alone promises immutable content AND attributes for the mount lifetime.
// Writable caching requires synchronous invalidation and live backend stat.
using InvalidateFile = void (*)(FileIdentity);
using CachedRead = IoResult (*)(const BackendOps&, void*, FileIdentity, u64 size,
                                   u64 offset, void*, u32 bytes);
Status register_backend(const BackendOps&, void* context, bool readonly, MountRef&, bool executable = false,
                        CachedRead reader = nullptr, InvalidateFile invalidate = nullptr);
Status unregister_backend(MountRef&);
Status attach_root(const MountRef&);
Status attach_mount(const MountRef&, const PathRef& covered_directory);
// Boot rollback only: no live paths, nodes or child mounts may remain.
Status detach_mount(const MountRef&);
}
#endif
