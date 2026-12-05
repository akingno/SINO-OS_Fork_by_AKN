#ifndef SINO_VFS_BACKEND_H
#define SINO_VFS_BACKEND_H
#include "vfs.h"

// Backend implementers only. Loaders and the object/ABI layer use vfs.h.
namespace vfs {
struct BackendStat {
  NodeKind kind;
  u64 size;
  u32 uid, gid, mode, links;
  u64 access_time, modify_time, change_time;
};
struct BackendEntry {
  u64 object_key, next_cookie;
  NodeKind kind;
  u32 name_length;
  char name[NameMax];
};
struct BackendOps {
  // Keys are volume-local, nonzero, and never names or memory addresses.
  Status (*root)(void*, u64& key);
  // load runs once per live node, may allocate/read, and rolls back on failure.
  // A successful load pins the backing inode/key even after its last unlink.
  Status (*load)(void*, u64 key, BackendStat&);
  // Paired with load. MUST NOT allocate, block, or access a device. If disk
  // cleanup is needed, load/mutation must already supply an intrusive task.
  void (*forget)(void*, u64 key);
  Status (*stat)(void*, u64 key, BackendStat&);
  // lookup returns a borrowed key; VFS acquires/shares the live node.
  Status (*lookup)(void*, u64 parent, Name, u64& key);
  Status (*iterate)(void*, u64 directory, u64 cookie, BackendEntry&, bool& done);
  IoResult (*read_at)(void*, u64 key, u64 offset, void*, u32 bytes);

  // Provisional backend shapes, not a wire ABI. All names have resolved parents.
  // Caller reserves output objects and change tickets before any side effect.
  // create is exclusive; rename never overwrites. remove's kind is explicit.
  Status (*create)(void*, u64 parent, Name, NodeKind, u64& key);
  Status (*remove)(void*, u64 parent, Name, NodeKind);
  Status (*rename)(void*, u64 source_parent, Name, u64 target_parent, Name);
  IoResult (*write_at)(void*, u64 key, u64 offset, const void*, u32 bytes);
  Status (*truncate)(void*, u64 key, u64 length);
  // stage supplies an unlinked key; it inherits target metadata or defaults.
  Status (*stage)(void*, u64 parent, const BackendStat* inherit, u64& private_key);
  // VFS rechecks the observation immediately before this synchronous call.
  // Replace the name with the staged inode; retain old inodes for links/readers.
  Status (*publish)(void*, u64 parent, Name, u64 private_key, u64& published_key);
  // Publication is namespace visibility. Commit separately confirms durability
  // of the requested key/change and must never silently succeed if unsupported.
  Status (*commit)(void*, u64 key, u64 change);
  // Actual directory parent in this volume, not VFS mount traversal. Directory
  // hard links are unsupported. Never reparse a full path to obtain this key.
  Status (*parent)(void*, u64 directory, u64& parent_key);
};
constexpr u32 MountCapacity = 16;
// Operations/context must outlive registration; a mount owns the registry ref.
// No dynamic unmount syscall. unregister_backend is for unattached boot rollback
// and isolated backend tests, and rejects every other live reference.
Status register_backend(const BackendOps&, void* context, bool readonly, MountRef&);
Status unregister_backend(MountRef&);
Status attach_root(const MountRef&);
Status attach_mount(const MountRef&, const PathRef& covered_directory);
// Boot rollback only: no live paths, nodes or child mounts may remain.
Status detach_mount(const MountRef&);
}
#endif
