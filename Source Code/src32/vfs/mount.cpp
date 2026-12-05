#include "internal.h"
#include "../mm/kmalloc.h"

namespace vfs {
namespace detail { Registry registry{}; }
using namespace detail;

Status register_backend(const BackendOps& ops, void* context, bool readonly, MountRef& out) {
  if (out.valid() || !ops.root || !ops.load || !ops.forget || !ops.stat) { return Status::Invalid; }
  u32 slot = 0;
  while (slot < MountCapacity && registry.slots[slot]) { ++slot; }
  if (slot == MountCapacity || !registry.mounts.available(1)) { return Status::Limit; }
  auto* mount = static_cast<Mount*>(kzalloc(sizeof(Mount)));
  if (!mount) { return Status::NoMemory; }
  u64 key = 0;
  Status status = ops.root(context, key);
  if (status != Status::Ok || !key) {
    kfree(mount); return status == Status::Ok ? Status::Corrupt : status;
  }
  registry.mounts.take(1, mount->id);
  mount->root_key = key; mount->ops = &ops; mount->context = context;
  mount->readonly = readonly; mount->slot = slot;
  mount->refs.value = 2; // Registry plus returned reference.
  registry.slots[slot] = mount; Access::set(out, mount);
  return Status::Ok;
}
Status unregister_backend(MountRef& ref) {
  Mount* mount = Access::get(ref);
  if (!mount) { return Status::BadHandle; }
  if (mount->refs.value != 2 || mount->nodes) { return Status::Busy; }
  registry.slots[mount->slot] = nullptr;
  Access::set(ref, static_cast<Mount*>(nullptr)); kfree(mount);
  return Status::Ok;
}
Status retain(const MountRef& source, MountRef& out) {
  if (out.valid()) { return Status::Invalid; }
  Mount* mount = Access::get(source);
  if (!mount) { return Status::BadHandle; }
  Status status = mount->refs.retain();
  if (status == Status::Ok) { Access::set(out, mount); }
  return status;
}
void release(MountRef& ref) {
  Mount* mount = Access::get(ref);
  if (!mount) { return; }
  Access::set(ref, static_cast<Mount*>(nullptr)); --mount->refs.value;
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
}
