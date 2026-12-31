#ifndef PAVONIS_VFS_INTERNAL_H
#define PAVONIS_VFS_INTERNAL_H
#include "backend.h"
// Read-only host observation, not a user ABI. Includes loading/reserved nodes
// and reserved/closing open states until their physical release.
extern "C" {
extern volatile u32 vfs_live_nodes, vfs_open_states;
extern volatile u64 vfs_mount_references;
}

namespace vfs {
Status directory_move_status(const PathRef& source, const PathRef& target_parent);
Status prepare_change(const NodeRef&, ChangeKind, ChangeTicket&);
Status check_observation(const Observation&);
}

namespace vfs::detail {
struct Sequence {
  u64 last = 0;
  bool available(u32 count, u64 limit = ~0ull) const {
    return last <= limit && (u64)count <= limit - last;
  }
  Status take(u32 count, u64& first, u64 limit = ~0ull) {
    if (!count || !available(count, limit)) { return Status::Limit; }
    first = last + 1; last += count; return Status::Ok;
  }
};
struct ReferenceCount {
  u32 value = 0;
  Status retain(u32 limit = ~0u) {
    if (value >= limit) { return Status::Limit; }
    ++value; return Status::Ok;
  }
};
struct Node;
struct Mount {
  const BackendOps* ops;
  CachedRead reader;
  InvalidateFile invalidate;
  bool immutable() const { return reader && !invalidate; }
  void discard(u64 key) const {
    if (invalidate && key) { invalidate({id, key}); }
  }
  void* context;
  u64 id, root_key;
  Sequence changes;
  u64 mutations = 0;
  ReferenceCount refs;
  Node* nodes;
  WaitQueue loaded;
  Mutex commit_mutex;
  ReleaseFence background_reclaim;
  u32 slot;
  bool readonly, executable, attached;
  PathRef covered;
};
inline Status retain_mount(Mount& mount) {
  Status s = mount.refs.retain(); if (s == Status::Ok) { ++vfs_mount_references; } return s;
}
inline void drop_mount(Mount& mount) { --mount.refs.value; --vfs_mount_references; }
struct Node {
  Mount* mount;
  BackendStat loaded_stat;
  Node* previous;
  Node* next;
  u64 key, instance, change, directory_change, ancestry_version;
  NodeKind kind;
  ReferenceCount refs;
  u32 cwd_pins;
  bool changing, loading, deleted, sealed;
  Mutex mutex;
};
struct Registry {
  Mount* slots[MountCapacity];
  Sequence mounts, instances;
  Mount* namespace_root;
  u32 namespace_writers, walkers;
};
extern Registry registry;
extern Mutex topology;
// Fixed mount topology may sleep while inspecting ancestry. Directory mutation
// and that inspection exclude one another, without blocking unrelated walks.
class NamespaceMutation {
  bool active_;
public:
  NamespaceMutation() : active_(!topology.locked()) { if (active_) { ++registry.namespace_writers; } }
  ~NamespaceMutation() { if (active_) { --registry.namespace_writers; } }
  explicit operator bool() const { return active_; }
};
// Even versions are stable. A directory move/removal holds its node mutex
// across the odd version; unrelated path walks never observe this domain.
class AncestryChange {
  Node* node_;
public:
  explicit AncestryChange(Node* node) : node_(nullptr) {
    if (node && node->ancestry_version <= ~0ull - 2) {
      node_ = node; ++node_->ancestry_version;
    }
  }
  ~AncestryChange() {
    if (node_) { ++node_->ancestry_version; }
  }
  explicit operator bool() const { return node_ != nullptr; }
};
struct Access {
  template<typename T> static T* get(const Reference<T>& ref) { return ref.pointer_; }
  template<typename T> static void set(Reference<T>& ref, T* pointer) { ref.pointer_ = pointer; }
  static bool& owns_lock(ChangeTicket& t) { return t.owns_lock_; }
  static Mutex& mutex(const Stage& s) { return s.mutex_; }
  static NodeRef& node(ChangeTicket& t) { return t.node_; }
  static u64& change(ChangeTicket& t) { return t.change_; }
  static u64& directory(ChangeTicket& t) { return t.directory_; }
  static NodeRef& parent(Observation& o) { return o.parent_; }
  static const NodeRef& parent(const Observation& o) { return o.parent_; }
  static NodeRef& target(Observation& o) { return o.target_; }
  static const NodeRef& target(const Observation& o) { return o.target_; }
  static Name name(const Observation& o) { return {o.name_, o.length_}; }
  static void name(Observation& o, Name name) {
    for (u32 i = 0; i < name.length; ++i) { o.name_[i] = name.bytes[i]; }
    o.length_ = name.length;
  }
  static u64& change(Observation& o) { return o.change_; }
  static u64 change(const Observation& o) { return o.change_; }
  static Expectation& expectation(Observation& o) { return o.expectation_; }
  static Expectation expectation(const Observation& o) { return o.expectation_; }
  static Node*& reserved(NodeReservation& r) { return r.node_; }
  static Observation& observation(Stage& s) { return s.observation_; }
  static NodeRef& data(Stage& s) { return s.data_; }
  static const NodeRef& data(const Stage& s) { return s.data_; }
  static u64& published_change(Stage& s) { return s.published_change_; }
  static u64 published_change(const Stage& s) { return s.published_change_; }
  static u64& commit_sequence(Stage& s) { return s.commit_sequence_; }
  static u64 commit_sequence(const Stage& s) { return s.commit_sequence_; }
  static bool& published(Stage& s) { return s.published_; }
  static bool published(const Stage& s) { return s.published_; }
  static bool& durable(Stage& s) { return s.durable_; }
  static bool durable(const Stage& s) { return s.durable_; }
};
// Locked helpers are only called with the operation's explicit lock set.
Status lookup_locked(const NodeRef&, Name, NodeRef&);
Status stat_locked(const NodeRef&, NodeStat&);
Status prepare_change_locked(const NodeRef&, ChangeKind, ChangeTicket&, bool retiring = false);
Status check_observation_locked(const Observation&);
Status directory_move_status_locked(const PathRef&, const PathRef&);
Status namespace_root_locked(PathRef&);
// Up to four live nodes, sorted by non-reused instance identity; duplicates
// removed. Callers hold references for the full lifetime of the lock set.
class NodeLocks {
  Node* nodes_[4]{};
  u32 count_ = 0, held_ = 0;
public:
  NodeLocks(Node* a, Node* b = nullptr, Node* c = nullptr, Node* d = nullptr) {
    Node* input[] = {a,b,c,d};
    for (Node* n : input) if (n) {
      u32 i = 0; while (i < count_ && nodes_[i]->instance < n->instance) ++i;
      if (i < count_ && nodes_[i] == n) continue;
      for (u32 j = count_; j > i; --j) nodes_[j] = nodes_[j-1];
      nodes_[i] = n; ++count_;
    }
    while (held_ < count_ && nodes_[held_]->mutex.lock()) ++held_;
  }
  ~NodeLocks() { while (held_) nodes_[--held_]->mutex.unlock(); }
  explicit operator bool() const { return held_ == count_; }
  NodeLocks(const NodeLocks&) = delete;
};
Status acquire(Mount&, u64 key, NodeRef&);
inline void forget(Mount& mount, u64 key) {
  ReclaimSink sink(mount.background_reclaim); mount.ops->forget(mount.context, key, sink);
}
Status valid_name(Name);
bool valid_kind(NodeKind);
Status inspect_path(const PathRef&, bool require_attached = true);
Status path_for(Mount&, u64 key, PathRef&);
void take_path(PathRef& source, PathRef& empty_output);
bool same_path(const PathRef&, const PathRef&);
Mount* covering_mount(const PathRef&);
Status follow_mounts(PathRef&);
Status parent_path(const PathRef&, PathRef&);
Status visible_path(const PathRef&);
Status adopt_node(NodeReservation&, const CreatedNode&, NodeRef&, ReclaimSink* sink = nullptr);
}
#endif
