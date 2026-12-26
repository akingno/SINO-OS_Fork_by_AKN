#include "internal.h"
#include "../mm/kmalloc.h"

namespace vfs {
using namespace detail;
namespace detail {
Status parent_path(const PathRef& source, PathRef& out) {
  Status status = inspect_path(source);
  if (status != Status::Ok) { return status; }
  const PathRef* base = &source;
  Node* node = Access::get(base->node);
  if (node->kind != NodeKind::Directory) { return Status::NotDirectory; }
  if (node->key == node->mount->root_key) {
    if (node->mount == registry.namespace_root) { return retain(source, out); }
    base = &node->mount->covered;
    status = inspect_path(*base);
    if (status != Status::Ok) { return Status::Corrupt; }
    node = Access::get(base->node);
  }
  Mount& mount = *node->mount;
  if (!mount.ops->parent) { return Status::NotSupported; }
  u64 key = 0;
  status = mount.ops->parent(mount.context, node->key, key);
  if (status != Status::Ok) { return status; }
  if (key == node->key) { return Status::Loop; }
  status = path_for(mount, key, out);
  if (status != Status::Ok) { return status; }
  if (Access::get(out.node)->kind != NodeKind::Directory) { release(out); return Status::Corrupt; }
  return Status::Ok;
}
Status visible_path(const PathRef& source) {
  PathRef current;
  Status status = retain(source, current);
  if (status != Status::Ok) { return status; }
  for (u32 steps = 0; steps < ParentWalkLimit; ++steps) {
    if (covering_mount(current)) { status = Status::Busy; break; }
    Node* node = Access::get(current.node);
    if (node->mount == registry.namespace_root && node->key == node->mount->root_key) {
      status = Status::Ok; break;
    }
    PathRef next;
    status = parent_path(current, next);
    if (status != Status::Ok) { break; }
    release(current); take_path(next, current);
    status = Status::Loop;
  }
  release(current); return status;
}
}
namespace {
// This frame stores ownership only. Components borrow the caller's prepared
// path bytes for this synchronous request, never for a deferred cleanup task.
struct WalkFrame { PathRef path; u64 ancestry; };
struct Walk {
  WalkFrame* frames;
  u32 used, capacity;
  ResolveMode mode;
};
}

struct WorkingDirectory {
  Walk chain;
  u32 refs;
  char name[PathBytes];
};

namespace {
Status sample(WalkFrame& frame) {
  Node* node = Access::get(frame.path.node);
  if (node->kind != NodeKind::Directory) { return Status::Ok; }
  Lock lock(node->mutex);
  if (!lock) { return Status::Closed; }
  if (node->deleted) { return Status::NotFound; }
  frame.ancestry = node->ancestry_version;
  return Status::Ok;
}
Status revalidate(const Walk& walk) {
  for (u32 i = 0; i < walk.used; ++i) {
    Node* node = Access::get(walk.frames[i].path.node);
    if (node->kind != NodeKind::Directory) { continue; }
    if (node->ancestry_version != walk.frames[i].ancestry) {
      // Wait for an in-progress move before retrying, without holding any
      // other node lock. Eight tight retries must not starve the mutator.
      if (node->ancestry_version & 1) {
        Lock lock(node->mutex);
        if (!lock) { return Status::Closed; }
      }
      return Status::Again;
    }
  }
  return Status::Ok;
}
void clear(Walk& walk) {
  while (walk.used) { release(walk.frames[--walk.used].path); }
  kfree(walk.frames); walk.frames = nullptr;
}
Status validate(PathView path, u32& components) {
  if (!path.bytes || !path.length) { return Status::Invalid; }
  if (path.length >= PathBytes) { return Status::NameTooLong; }
  components = 0;
  u32 component_bytes = 0;
  for (u32 i = 0; i < path.length; ++i) {
    if (!path.bytes[i]) { return Status::Invalid; }
    if (path.bytes[i] == '/') { component_bytes = 0; }
    else if (++component_bytes > NameMax) { return Status::NameTooLong; }
    if (path.bytes[i] != '/' && (!i || path.bytes[i - 1] == '/')) { ++components; }
  }
  return Status::Ok;
}
Status begin(ResolveMode mode, const PathRef* anchor, u32 components, Walk& walk, const WorkingDirectory* base) {
  if (mode != ResolveMode::KernelAbsolute && mode != ResolveMode::Beneath) { return Status::Invalid; }
  if (mode == ResolveMode::KernelAbsolute) {
    if (anchor) { return Status::Invalid; }
  } else {
    if (!anchor) { return Status::BadHandle; }
    Status status = inspect_path(*anchor);
    if (status != Status::Ok) { return status; }
    if (Access::get(anchor->node)->kind != NodeKind::Directory) { return Status::NotDirectory; }
  }
  // At most 2048 components fit in 4095 bytes. Allocate only the actual request
  // depth bound, so even a maximum path never consumes the 8 KiB thread stack.
  if (base && (!anchor || !same_path(*anchor, cwd_root(base)))) { return Status::Denied; }
  walk.capacity = components + (base ? base->chain.used : 1);
  walk.frames = static_cast<WalkFrame*>(kzalloc(walk.capacity * sizeof(WalkFrame)));
  if (!walk.frames) { return Status::NoMemory; }
  walk.mode = mode;
  if (base) {
    // Seed the traversal with held identities. No lookup of the saved spelling.
    for (u32 i = 0; i < base->chain.used; ++i) {
      const auto& source = base->chain.frames[i];
      auto status = retain(source.path, walk.frames[i].path);
      if (status != Status::Ok) { clear(walk); return status; }
      walk.frames[i].ancestry = source.ancestry;
      ++walk.used;
    }
    return Status::Ok;
  }
  Status status = mode == ResolveMode::KernelAbsolute ? namespace_root_locked(walk.frames[0].path) :
      retain(*anchor, walk.frames[0].path);
  if (status != Status::Ok) { clear(walk); return status; }
  walk.used = 1;
  status = follow_mounts(walk.frames[0].path);
  if (status == Status::Ok) { status = sample(walk.frames[0]); }
  if (status != Status::Ok) { clear(walk); }
  return status;
}
bool dot(Name name) { return name.length == 1 && name.bytes[0] == '.'; }
bool dotdot(Name name) { return name.length == 2 && name.bytes[0] == '.' && name.bytes[1] == '.'; }
Status step(Walk& walk, Name name) {
  PathRef& current = walk.frames[walk.used - 1].path;
  if (Access::get(current.node)->kind != NodeKind::Directory) { return Status::NotDirectory; }
  if (dot(name)) { return Status::Ok; }
  if (dotdot(name)) {
    if (walk.used == 1) { return walk.mode == ResolveMode::Beneath ? Status::Denied : Status::Ok; }
    release(walk.frames[--walk.used].path); return Status::Ok;
  }
  if (walk.used == walk.capacity) { return Status::Loop; }
  PathRef next;
  Status status = lookup(current.node, name, next.node);
  if (status != Status::Ok) { return status; }
  status = retain(current.mount, next.mount);
  if (status == Status::Ok) { status = follow_mounts(next); }
  if (status != Status::Ok) { release(next); return status; }
  Node* child = Access::get(next.node);
  // Symlink traversal is not implemented; do not mistake it for ENOENT or a
  // directory. A separate readlink/follow mechanism can be introduced later.
  if (child->kind == NodeKind::Symlink) { release(next); return Status::NotSupported; }
  if (child->kind == NodeKind::Directory) {
    for (u32 i = 0; i < walk.used; ++i) {
      if (same_path(next, walk.frames[i].path)) { release(next); return Status::Loop; }
    }
  }
  auto& frame = walk.frames[walk.used++];
  take_path(next, frame.path); return sample(frame);
}
Status walk_path(ResolveMode mode, const PathRef* anchor, PathView path,
                 PathRef* result, ParentPath* parent, Walk* pinned = nullptr) {
  u32 components = 0;
  Status status = validate(path, components);
  if (status != Status::Ok) { return status; }
  if (mode == ResolveMode::KernelAbsolute && path.bytes[0] != '/') { return Status::Invalid; }
  if (mode == ResolveMode::Beneath && path.bytes[0] == '/') {
    if (!path.base) return Status::Invalid;
    if (!anchor || !same_path(*anchor,cwd_root(path.base))) return Status::Denied;
    // Retain the delegated anchor, never restart from the global namespace.
    path.base = nullptr;
  }
  if (topology.locked()) { return Status::Again; }
  struct WalkGuard { WalkGuard() { ++registry.walkers; } ~WalkGuard() { --registry.walkers; } } guard;
  Walk walk{};
  status = begin(mode, anchor, components, walk, path.base);
  if (status != Status::Ok) { return status; }
  u32 cursor = 0;
  bool final_parent = false;
  while (cursor < path.length) {
    while (cursor < path.length && path.bytes[cursor] == '/') { ++cursor; }
    if (cursor == path.length) { break; }
    u32 start = cursor;
    while (cursor < path.length && path.bytes[cursor] != '/') { ++cursor; }
    Name name{path.bytes + start, cursor - start};
    u32 after = cursor;
    while (after < path.length && path.bytes[after] == '/') { ++after; }
    status = revalidate(walk);
    if (status != Status::Ok) { break; }
    if (parent && after == path.length) {
      PathRef& current = walk.frames[walk.used - 1].path;
      if (Access::get(current.node)->kind != NodeKind::Directory) { status = Status::NotDirectory; break; }
      status = valid_name(name);
      if (status != Status::Ok) { break; }
      status = retain(current, parent->parent);
      if (status != Status::Ok) { break; }
      for (u32 i = 0; i < name.length; ++i) { parent->final_name[i] = name.bytes[i]; }
      parent->name_length = name.length; parent->require_directory = cursor < path.length;
      final_parent = true; break;
    }
    status = step(walk, name);
    if (status != Status::Ok) { break; }
    status = revalidate(walk);
    if (status != Status::Ok) { break; }
    cursor = after;
  }
  const auto validation = revalidate(walk);
  if (validation != Status::Ok) { status = validation; }
  if (status == Status::Ok) {
    if (parent) {
      if (!final_parent) { status = Status::Busy; } // Namespace root has no mutable final name.
    } else {
      PathRef& current = walk.frames[walk.used - 1].path;
      if (path.bytes[path.length - 1] == '/' && Access::get(current.node)->kind != NodeKind::Directory) {
        status = Status::NotDirectory;
      } else if (pinned) {
        if (Access::get(current.node)->kind != NodeKind::Directory) { status = Status::NotDirectory; }
        else {
          // No sleep between the last ancestry validation and publication.
          // Mutations recheck the pin under their volume and node locks.
          for (u32 i = 0; i < walk.used; ++i) { ++Access::get(walk.frames[i].path.node)->cwd_pins; }
          *pinned = walk;
          return Status::Ok;
        }
      } else { take_path(current, *result); }
    }
  }
  if (status != Status::Ok) {
    if (result) { release(*result); }
    if (parent) { release(*parent); }
  }
  clear(walk); return status;
}
}

Status pin_directory(const PathRef& root, PathView path, WorkingDirectory*& out) {
  if (out) { return Status::Invalid; }
  auto* dir = static_cast<WorkingDirectory*>(kzalloc(sizeof(WorkingDirectory)));
  if (!dir) { return Status::NoMemory; }
  Status status = Status::Again;
  for (u32 attempt = 0; status == Status::Again && attempt < 8; ++attempt) {
    status = walk_path(ResolveMode::Beneath, &root, path, nullptr, nullptr, &dir->chain);
  }
  if (status != Status::Ok) { kfree(dir); return status; }
  dir->refs = 1;
  // Only record spelling after the complete raw walk succeeded (no symlinks).
  u32 used = 0;
  if (path.base && path.bytes[0] != '/' && path.base->name[1]) {
    while (path.base->name[used]) {
      dir->name[used] = path.base->name[used];
      ++used;
    }
  }
  for (u32 i = 0; i < path.length;) {
    if (path.bytes[i] == '/') { ++i; continue; }
    u32 first = i;
    while (i < path.length && path.bytes[i] != '/') { ++i; }
    Name name{path.bytes + first, i - first};
    if (dot(name)) { continue; }
    if (dotdot(name)) {
      while (used && dir->name[--used] != '/') {}
      continue;
    }
    if (used + 1 + name.length >= PathBytes) { drop_cwd(dir); return Status::NameTooLong; }
    dir->name[used++] = '/';
    for (u32 j = first; j < i; ++j) { dir->name[used++] = path.bytes[j]; }
  }
  if (!used) { dir->name[used++] = '/'; }
  dir->name[used] = 0;
  out = dir;
  return Status::Ok;
}
const PathRef& cwd_root(const WorkingDirectory* dir) { return dir->chain.frames[0].path; }
const char* cwd_name(const WorkingDirectory* dir) { return dir->name; }
WorkingDirectory* share_cwd(WorkingDirectory* dir) {
  if (dir) { ++dir->refs; }
  return dir;
}
bool drop_cwd_step(WorkingDirectory*& dir) {
  if (!dir) { return true; }
  if (dir->refs > 1) { --dir->refs; dir = nullptr; return true; }
  auto& walk = dir->chain;
  PathRef& path = walk.frames[--walk.used].path;
  --Access::get(path.node)->cwd_pins;
  release(path);
  if (walk.used) { return false; }
  kfree(walk.frames); kfree(dir); dir = nullptr;
  return true;
}
void drop_cwd(WorkingDirectory*& dir) { while (!drop_cwd_step(dir)) {} }

Status validate_path(PathView path) { u32 components = 0; return validate(path, components); }
Status resolve(ResolveMode mode, const PathRef* anchor, PathView path, PathRef& out) {
  if (out.mount.valid() || out.node.valid()) { return Status::Invalid; }
  Status status = Status::Again;
  for (u32 attempt = 0; attempt < 8 && status == Status::Again; ++attempt) {
    status = walk_path(mode, anchor, path, &out, nullptr);
  }
  return status;
}
Status resolve_parent(ResolveMode mode, const PathRef* anchor, PathView path, ParentPath& out) {
  if (out.parent.mount.valid() || out.parent.node.valid() || out.name_length) { return Status::Invalid; }
  Status status = Status::Again;
  for (u32 attempt = 0; attempt < 8 && status == Status::Again; ++attempt) {
    status = walk_path(mode, anchor, path, nullptr, &out);
  }
  return status;
}
void release(ParentPath& parent) {
  release(parent.parent); parent.name_length = 0; parent.require_directory = false;
}
Status namespace_change_status(const NodeRef& ref) {
  Node* node = Access::get(ref);
  if (!node) { return Status::BadHandle; }
  if (node->cwd_pins || node->key == node->mount->root_key) { return Status::Busy; }
  for (Mount* mount : registry.slots) {
    if (mount && mount->attached && Access::get(mount->covered.node) == node) { return Status::Busy; }
  }
  return Status::Ok;
}
Status detail::directory_move_status_locked(const PathRef& source, const PathRef& destination) {
  Status status = inspect_path(source);
  if (status != Status::Ok) { return status; }
  status = inspect_path(destination);
  if (status != Status::Ok) { return status; }
  if (Access::get(source.mount) != Access::get(destination.mount)) { return Status::CrossDevice; }
  if (Access::get(source.node)->kind != NodeKind::Directory ||
      Access::get(destination.node)->kind != NodeKind::Directory) { return Status::NotDirectory; }
  if (same_path(source, destination)) { return Status::Invalid; }
  status = namespace_change_status(source.node);
  if (status != Status::Ok) { return status; }
  PathRef current;
  status = retain(destination, current);
  if (status != Status::Ok) { return status; }
  for (u32 steps = 0; steps < ParentWalkLimit; ++steps) {
    if (same_path(source, current)) { status = Status::Invalid; break; }
    Node* node = Access::get(current.node);
    if (node->mount == Access::get(source.mount) && node->key == node->mount->root_key) {
      status = Status::Ok; break;
    }
    PathRef next;
    status = parent_path(current, next);
    if (status != Status::Ok) { break; }
    release(current); take_path(next, current); status = Status::Loop;
  }
  release(current); return status;
}
}

namespace vfs {
Status directory_move_status(const PathRef& source, const PathRef& destination) {
  if (!source.mount.valid()) { return Status::BadHandle; }
  detail::Lock lock(detail::Access::get(source.mount)->commit_mutex); if (!lock) return Status::Closed;
  return detail::directory_move_status_locked(source, destination);
}
}
