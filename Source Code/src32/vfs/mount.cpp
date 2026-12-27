#include "internal.h"
#include "../mm/kmalloc.h"
extern "C" {
volatile u32 vfs_live_nodes = 0, vfs_open_states = 0;
volatile u64 vfs_mount_references = 0;
}

namespace vfs {
namespace detail { Registry registry{}; Mutex topology{}; }
using namespace detail;

Status register_backend(const BackendOps& ops, void* context, bool readonly, MountRef& out, bool executable,
                        CachedRead reader, InvalidateFile invalidate) {
  if ((reader && !ops.read_at) || (readonly ? invalidate != nullptr : !!reader != !!invalidate)) { return Status::Invalid; }
  Lock topology_lock(topology); if (!topology_lock) { return Status::Closed; }
  if (out.valid() || !ops.root || !ops.load || !ops.forget || !ops.stat) { return Status::Invalid; }
  u32 slot = 0;
  while (slot < MountCapacity && registry.slots[slot]) { ++slot; }
  if (slot == MountCapacity || !registry.mounts.available(1)) { return Status::Limit; }
  auto* mount = static_cast<Mount*>(kzalloc(sizeof(Mount)));
  if (!mount) { return Status::NoMemory; }
  u64 key = 0;
  Status status = ops.root(context, key);
  if (status == Status::Ok && cancelled()) status = Status::Closed;
  if (status != Status::Ok || !key) {
    kfree(mount); return status == Status::Ok ? Status::Corrupt : status;
  }
  registry.mounts.take(1, mount->id);
  mount->root_key = key; mount->ops = &ops; mount->context = context;
  mount->reader = reader; mount->invalidate = invalidate;
  mount->readonly = readonly; mount->executable = executable; mount->slot = slot;
  mount->refs.value = 2; // Registry plus returned reference.
  vfs_mount_references += 2;
  registry.slots[slot] = mount; Access::set(out, mount);
  return Status::Ok;
}
Status unregister_backend(MountRef& ref) {
  // No sleep/callback below: maintenance may detach only while topology is idle.
  if (topology.locked() || registry.walkers || registry.namespace_writers) return Status::Busy;
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  if (mount->attached || mount->refs.value != 2 || mount->nodes) { return Status::Busy; }
  registry.slots[mount->slot] = nullptr;
  vfs_mount_references -= 2;
  Access::set(ref, static_cast<Mount*>(nullptr)); kfree(mount);
  return Status::Ok;
}
Status retain(const MountRef& source, MountRef& out) {
  if (out.valid()) { return Status::Invalid; }
  Mount* mount = Access::get(source);
  if (!mount) { return Status::BadHandle; }
  Status status = retain_mount(*mount);
  if (status == Status::Ok) { Access::set(out, mount); }
  return status;
}
void release(MountRef& ref) {
  Mount* mount = Access::get(ref);
  if (!mount) { return; }
  Access::set(ref, static_cast<Mount*>(nullptr)); drop_mount(*mount);
}
Status executable_status(const NodeRef& ref) {
  Node* file = Access::get(ref);
  if (!file) return Status::BadHandle;
  if (file->kind == NodeKind::Directory) return Status::IsDirectory;
  if (file->kind != NodeKind::Regular) return Status::NotSupported;
  return file->mount->executable ? Status::Ok : Status::Denied;
}
u64 mount_identity(const MountRef& ref) {
  Mount* mount = Access::get(ref); return mount ? mount->id : 0;
}
Status root(const MountRef& ref, NodeRef& out) {
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  Status status = acquire(*mount, mount->root_key, out);
  if (status == Status::Ok && Access::get(out)->kind != NodeKind::Directory) {
    release(out); return Status::Corrupt;
  }
  return status;
}
namespace detail {
Status inspect_path(const PathRef& path, bool require_attached) {
  Mount* mount = Access::get(path.mount);
  Node* node = Access::get(path.node);
  if (!mount || !node) { return Status::BadHandle; }
  if (node->mount != mount) { return Status::Invalid; }
  if (node->deleted) { return Status::NotFound; }
  if (require_attached && !mount->attached) { return Status::BadHandle; }
  return Status::Ok;
}
Status path_for(Mount& mount, u64 key, PathRef& out) {
  if (out.mount.valid() || out.node.valid()) { return Status::Invalid; }
  Status status = acquire(mount, key, out.node);
  if (status != Status::Ok) { return status; }
  status = retain_mount(mount);
  if (status != Status::Ok) { release(out.node); return status; }
  Access::set(out.mount, &mount); return Status::Ok;
}
void take_path(PathRef& source, PathRef& out) {
  Access::set(out.node, Access::get(source.node));
  Access::set(out.mount, Access::get(source.mount));
  Access::set(source.node, static_cast<Node*>(nullptr));
  Access::set(source.mount, static_cast<Mount*>(nullptr));
}
bool same_path(const PathRef& a, const PathRef& b) {
  return Access::get(a.mount) == Access::get(b.mount) && Access::get(a.node) == Access::get(b.node);
}
Mount* covering_mount(const PathRef& path) {
  for (Mount* mount : registry.slots) {
    if (mount && mount->attached && mount->covered.node.valid() && same_path(mount->covered, path)) {
      return mount;
    }
  }
  return nullptr;
}
Status follow_mounts(PathRef& path) {
  for (u32 hops = 0; hops < MountCapacity; ++hops) {
    Mount* mount = covering_mount(path);
    if (!mount) { return Status::Ok; }
    PathRef next;
    Status status = path_for(*mount, mount->root_key, next);
    if (status != Status::Ok) { return status; }
    if (Access::get(next.node)->kind != NodeKind::Directory) { release(next); return Status::Corrupt; }
    release(path); take_path(next, path);
  }
  return Status::Loop;
}
}
Status attach_root(const MountRef& ref) {
  if (registry.walkers || registry.namespace_writers) { return Status::Busy; }
  Lock topology_lock(topology); if (!topology_lock) { return Status::Closed; }
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  if (mount->attached || registry.namespace_root) { return Status::Busy; }
  NodeRef check;
  Status status = root(ref, check);
  if (status != Status::Ok) { return status; }
  release(check); mount->attached = true; registry.namespace_root = mount;
  return Status::Ok;
}
Status attach_mount(const MountRef& ref, const PathRef& covered) {
  if (registry.walkers || registry.namespace_writers) { return Status::Busy; }
  Lock topology_lock(topology); if (!topology_lock) { return Status::Closed; }
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  if (mount->attached) { return Status::Busy; }
  Status status = inspect_path(covered);
  if (status != Status::Ok) { return status; }
  Node* node = Access::get(covered.node);
  if (node->kind != NodeKind::Directory) { return Status::NotDirectory; }
  if (node->mount == mount) { return Status::Loop; }
  if (node->key == node->mount->root_key) { return Status::Busy; }
  status = visible_path(covered);
  if (status != Status::Ok) { return status; }
  NodeRef check;
  status = root(ref, check);
  if (status != Status::Ok) { return status; }
  release(check);
  status = retain(covered, mount->covered);
  if (status != Status::Ok) { return status; }
  mount->attached = true; return Status::Ok;
}
Status detach_mount(const MountRef& ref) {
  // No sleep/callback below: maintenance may detach only while topology is idle.
  if (topology.locked() || registry.walkers || registry.namespace_writers) return Status::Busy;
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  if (!mount->attached) { return Status::Invalid; }
  if (mount->nodes || mount->refs.value != 2) { return Status::Busy; }
  if (registry.namespace_root == mount) { registry.namespace_root = nullptr; }
  mount->attached = false; release(mount->covered); return Status::Ok;
}
Status detail::namespace_root_locked(PathRef& out) {
  if (out.mount.valid() || out.node.valid()) { return Status::Invalid; }
  Mount* mount = registry.namespace_root;
  if (!mount) { return Status::NotFound; }
  Status status = path_for(*mount, mount->root_key, out);
  if (status == Status::Ok && Access::get(out.node)->kind != NodeKind::Directory) {
    release(out); return Status::Corrupt;
  }
  return status;
}
}

namespace vfs {
Status namespace_root(PathRef& out) {
  if (out.mount.valid() || out.node.valid()) return Status::Invalid;
  // Maintenance can inspect an empty namespace without entering a sleepable
  // path. There is no scheduling point between this check and the return.
  if (!detail::registry.namespace_root) return Status::NotFound;
  detail::Lock lock(detail::topology); if (!lock) { return Status::Closed; }
  return detail::namespace_root_locked(out);
}
}
