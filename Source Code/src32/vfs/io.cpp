#include "internal.h"

namespace vfs {
using namespace detail;
Status mutation_stamp(const NodeRef& ref, MutationStamp& out) {
  if (!ref.valid()) { return Status::BadHandle; }
  Mount& mount=*Access::get(ref)->mount;
  Lock lock(mount.commit_mutex);
  if (!lock) { return Status::Closed; }
  out={mount.id,mount.mutations};
  return Status::Ok;
}
namespace {
// commit_mutex covers both the comparison and the backend effect. Even an
// uncertain failure consumes the serial. Never rebase a stale request.
Status begin_mutation(Mount& mount,const BackendCallContext* call) {
  if (call && call->expected) {
    if (call->expected->mount!=mount.id) { return Status::CrossDevice; }
    if (call->expected->sequence!=mount.mutations) { return Status::Changed; }
  }
  if (mount.mutations==~0ull) { return Status::Limit; }
  ++mount.mutations;
  return Status::Ok;
}
// These guards only return already-owned metadata/references. They never
// allocate, wait, flush or start device cleanup in their destructors.
struct CallContext {
  MountRef borrowed;
  ReclaimSink fallback;
  BackendCallContext value;
  CallContext(Mount* mount, BackendCallContext* call) : fallback(mount->background_reclaim), value{call ? call->reclaim : fallback, &borrowed} { Access::set(borrowed, mount); }
};
void drop_stage(Stage& stage, BackendCallContext* call) { if (call) { release(stage, call->reclaim); } else { release(stage); } }
struct DropObservation { BackendCallContext* call; Observation* ref = nullptr; ~DropObservation() { if (ref) { if (call) { release(*ref, call->reclaim); } else { release(*ref); } } } };
struct HeldNode { BackendCallContext* call; NodeRef ref; ~HeldNode() { if (call) { release(ref, call->reclaim); } else { release(ref); } } };
struct HeldPath { BackendCallContext* call; PathRef ref; ~HeldPath() { if (call) { release(ref, call->reclaim); } else { release(ref); } } };
struct Reserved { NodeReservation ref; ~Reserved() { release(ref); } };
struct Changes {
  ChangeTicket tickets[4];
  u32 count = 0;
  Status add(const NodeRef& ref, ChangeKind kind = ChangeKind::Content, const NodeRef* retire = nullptr) {
    if (count == 4) { return Status::Limit; }
    if (retire && (!ref.valid() || Access::get(*retire)!=Access::get(ref) || !Access::get(ref)->sealed)) {
      return Status::Changed;
    }
    Status status = prepare_change_locked(ref, kind, tickets[count],retire!=nullptr);
    if (status == Status::Ok) { ++count; }
    return status;
  }
  void finish(bool changed) {
    while (count) { finish_change(tickets[--count], changed); }
  }
  ~Changes() { finish(false); }
};
Status regular(const NodeRef& ref, Operation operation) {
  Status status = operation_status(ref, operation);
  if (status != Status::Ok) { return status; }
  Node* node = Access::get(ref);
  if (node->kind == NodeKind::Directory) { return Status::IsDirectory; }
  return node->kind == NodeKind::Regular ? Status::Ok : Status::NotSupported;
}
Status range(u64 offset, const void* buffer, u32 bytes) {
  if (bytes > IoMax) { return Status::Limit; }
  if (bytes && !buffer) { return Status::Invalid; }
  return (u64)bytes > ~0ull - offset ? Status::FileTooLarge : Status::Ok;
}
Status parent_request(const ParentPath& target, Operation operation) {
  Status status = inspect_path(target.parent);
  if (status != Status::Ok) { return status; }
  if (Access::get(target.parent.node)->kind != NodeKind::Directory) { return Status::NotDirectory; }
  status = valid_name(target.name());
  return status == Status::Ok ? operation_status(target.parent.node, operation) : status;
}
Status kind_status(NodeKind actual, NodeKind expected, bool require_directory) {
  if (require_directory && actual != NodeKind::Directory) { return Status::NotDirectory; }
  if (expected != NodeKind::Regular && expected != NodeKind::Directory) { return Status::NotSupported; }
  if (actual == NodeKind::Directory && expected != NodeKind::Directory) { return Status::IsDirectory; }
  if (actual != NodeKind::Directory && expected == NodeKind::Directory) { return Status::NotDirectory; }
  return actual == expected ? Status::Ok : Status::NotSupported;
}
Status changed_result(MutationResult result) {
  return result.status == Status::Ok && !result.changed ? Status::Corrupt : result.status;
}
bool published_unchanged(const Stage& stage) {
  return Access::get(Access::data(stage))->change == Access::published_change(stage);
}
Status commit_volume(const Node& node, u64& sequence) {
  const CommitResult result = node.mount->ops->commit(node.mount->context);
  if (result.status != Status::Ok) { return result.status; }
  if (!result.sequence) { return Status::Corrupt; }
  sequence = result.sequence; return Status::Ok;
}
}
static IoResult read_locked(const NodeRef& ref, u64 offset, void* buffer, u32 bytes) {
  Status status = range(offset, buffer, bytes);
  if (status == Status::Ok) { status = regular(ref, Operation::ReadAt); }
  if (status != Status::Ok || !bytes) { return {status, 0}; }
  NodeStat data{};
  status = stat_locked(ref, data);
  if (status != Status::Ok) { return {status, 0}; }
  if (offset >= data.size) { return {Status::Ok, 0}; }
  if (data.size - offset < bytes) { bytes = (u32)(data.size - offset); }
  Node* node = Access::get(ref);
  Mount& mount = *node->mount;
  IoResult result = mount.reader
      ? mount.reader(*mount.ops, mount.context, data.identity, data.size, offset, buffer, bytes)
      : mount.ops->read_at(mount.context, node->key, offset, buffer, bytes);
  return result.bytes <= bytes ? result : IoResult{Status::Corrupt, 0};
}
static IoResult write_locked(const NodeRef& ref, u64 offset, const void* buffer, u32 bytes, WriteIntent intent, BackendCallContext* call) {
  Status status = range(offset, buffer, bytes);
  if (status == Status::Ok) { status = regular(ref, Operation::WriteAt); }
  if (status != Status::Ok || !bytes) { return {status, 0}; }
  Changes changes;
  status = changes.add(ref);
  if (status != Status::Ok) { return {status, 0}; }
  Node* node = Access::get(ref);
  CallContext context(node->mount, call);
  const Status condition=begin_mutation(*node->mount,call);
  if (condition!=Status::Ok) { return {condition,0}; }
  WriteResult result = node->mount->ops->write_at(node->mount->context, node->key, offset, buffer, bytes, intent, context.value);
  // A failed transfer may have altered bytes even without a confirmed prefix.
  if (result.changed || result.bytes || result.status != Status::Ok) { node->mount->discard(node->key); }
  // A broken backend count makes output unusable, but must not leave an old
  // observation token apparently valid after a possible write.
  changes.finish(result.changed || result.bytes != 0);
  if (result.bytes > bytes || (result.bytes && !result.changed)) { return {Status::Corrupt, 0}; }
  return {result.status, result.bytes};
}
IoResult append(const NodeRef& ref, const void* buffer, u32 bytes, BackendCallContext* call) {
  if (!ref.valid()) { return {Status::BadHandle, 0}; }
  Lock volume_lock(Access::get(ref)->mount->commit_mutex); if (!volume_lock) { return {Status::Closed, 0}; }
  NodeLocks locks(Access::get(ref)); if (!locks) { return {Status::Closed, 0}; }
  Status status = range(0, buffer, bytes);
  if (status == Status::Ok) { status = regular(ref, Operation::WriteAt); }
  if (status != Status::Ok || !bytes) { return {status, 0}; }
  NodeStat data{};
  status = stat_locked(ref, data);
  if (status != Status::Ok) { return {status, 0}; }
  return write_locked(ref, data.size, buffer, bytes, WriteIntent::Append, call);
}
Status create(const ParentPath& target, NodeKind kind, NodeReservation& reservation, NodeRef& out,
              bool exclusive, bool* created_out, BackendCallContext* call) {
  if (created_out) { *created_out = false; }
  if (!target.parent.mount.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(target.parent.mount)->commit_mutex); if (!volume_lock) { return Status::Closed; }
  if (out.valid() || !Access::reserved(reservation)) { return Status::Invalid; }
  Status status = parent_request(target, Operation::Create);
  if (status != Status::Ok) { return status; }
  Node* reserved = Access::reserved(reservation);
  Mount& mount = *Access::get(target.parent.mount);
  if (reserved->mount != &mount) { return Status::CrossDevice; }
  if (reserved->kind != kind) { return Status::Invalid; }
  status = kind_status(kind, kind, target.require_directory);
  if (status != Status::Ok) { return status; }
  NodeLocks locks(Access::get(target.parent.node)); if (!locks) { return Status::Closed; }
  HeldNode existing{call};
  status = lookup_locked(target.parent.node, target.name(), existing.ref);
  if (status == Status::Ok) {
    if (exclusive) { return Status::Exists; }
    status = kind_status(Access::get(existing.ref)->kind, kind, target.require_directory);
    if (status == Status::Ok) { Access::set(out, Access::get(existing.ref)); Access::set<Node>(existing.ref, nullptr); release(reservation); }
    return status;
  }
  if (status != Status::NotFound) { return status; }
  Changes changes;
  status = changes.add(target.parent.node, ChangeKind::DirectoryEntries);
  if (status != Status::Ok) { return status; }
  CreatedNode created{};
  CallContext context(&mount, call);
  const Status condition=begin_mutation(mount,call);
  if (condition!=Status::Ok) { return condition; }
  MutationResult result = mount.ops->create(mount.context, Access::get(target.parent.node)->key,
                                           target.name(), kind, created, context.value);
  // Invalidate before any validation/adoption failure can leave a reused
  // key visible. The existing-file branch above never reaches this point.
  mount.discard(created.key);
  changes.finish(result.changed);
  status = changed_result(result);
  if (result.status == Status::Ok) {
    // Even a protocol error must return the successful load-equivalent pin.
    if (status != Status::Ok) {
      if (created.key) { mount.ops->forget(mount.context, created.key, context.value.reclaim); }
    } else { status = adopt_node(reservation, created, out, &context.value.reclaim); }
  }
  if (status == Status::Ok && created_out) { *created_out = true; }
  release(reservation); return status;
}
Status truncate(const NodeRef& ref, u64 length, BackendCallContext* call) {
  if (!ref.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(ref)->mount->commit_mutex); if (!volume_lock) { return Status::Closed; }
  NodeLocks locks(Access::get(ref)); if (!locks) { return Status::Closed; }
  Status status = regular(ref, Operation::Truncate);
  if (status != Status::Ok) { return status; }
  NodeStat data{};
  status = stat_locked(ref, data);
  if (status != Status::Ok || data.size == length) { return status; }
  Changes changes;
  status = changes.add(ref);
  if (status != Status::Ok) { return status; }
  Node* node = Access::get(ref);
  CallContext context(node->mount, call);
  const Status condition=begin_mutation(*node->mount,call);
  if (condition!=Status::Ok) { return condition; }
  MutationResult result = node->mount->ops->truncate(node->mount->context, node->key, length, context.value);
  node->mount->discard(node->key);
  changes.finish(result.changed); return changed_result(result);
}
Status remove(const ParentPath& target, NodeKind expected, BackendCallContext* call) {
  if (!target.parent.mount.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(target.parent.mount)->commit_mutex); if (!volume_lock) { return Status::Closed; }
  NamespaceMutation mutation; if (!mutation) { return Status::Busy; }
  Status status = parent_request(target, Operation::Remove);
  if (status != Status::Ok) { return status; }
  HeldNode node{call};
  status = lookup(target.parent.node, target.name(), node.ref);
  if (status != Status::Ok) { return status; }
  NodeLocks locks(Access::get(target.parent.node), Access::get(node.ref)); if (!locks) { return Status::Closed; }
  status = kind_status(Access::get(node.ref)->kind, expected, target.require_directory);
  if (status == Status::Ok) { status = namespace_change_status(node.ref); }
  if (status != Status::Ok) { return status; }
  Changes changes;
  status = changes.add(target.parent.node, ChangeKind::DirectoryEntries);
  if (status == Status::Ok) { status = changes.add(node.ref,ChangeKind::Content,call ? call->retire : nullptr); }
  if (status != Status::Ok) { return status; }
  Mount& mount = *Access::get(target.parent.mount);
  AncestryChange topology_change(expected == NodeKind::Directory ? Access::get(node.ref) : nullptr);
  if (expected == NodeKind::Directory && !topology_change) { return Status::Limit; }
  CallContext context(&mount, call);
  const Status condition=begin_mutation(mount,call);
  if (condition!=Status::Ok) { return condition; }
  MutationResult result = mount.ops->remove(mount.context, Access::get(target.parent.node)->key,
                                           target.name(), expected, context.value);
  if (result.changed && expected == NodeKind::Directory) { Access::get(node.ref)->deleted = true; }
  changes.finish(result.changed); return changed_result(result);
}
Status rename(const ParentPath& source, const ParentPath& destination, BackendCallContext* call) {
  if (!source.parent.mount.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(source.parent.mount)->commit_mutex); if (!volume_lock) { return Status::Closed; }
  NamespaceMutation mutation; if (!mutation) { return Status::Busy; }
  Status status = inspect_path(source.parent);
  if (status == Status::Ok) { status = inspect_path(destination.parent); }
  if (status != Status::Ok) { return status; }
  if (Access::get(source.parent.mount) != Access::get(destination.parent.mount)) { return Status::CrossDevice; }
  status = parent_request(source, Operation::Rename);
  if (status == Status::Ok) { status = parent_request(destination, Operation::Rename); }
  if (status != Status::Ok) { return status; }
  HeldPath node{call};
  status = lookup(source.parent.node, source.name(), node.ref.node);
  if (status != Status::Ok) { return status; }
  status = retain(source.parent.mount, node.ref.mount);
  if (status != Status::Ok) { return status; }
  NodeKind kind = Access::get(node.ref.node)->kind;
  status = kind_status(kind, kind, source.require_directory || destination.require_directory);
  if (status == Status::Ok) {
    status = kind == NodeKind::Directory ? directory_move_status_locked(node.ref, destination.parent) :
        namespace_change_status(node.ref.node);
  }
  if (status != Status::Ok) { return status; }
  HeldNode existing{call};
  status = lookup(destination.parent.node, destination.name(), existing.ref);
  if (status == Status::Ok) {
    return Access::get(existing.ref)->cwd_pins ? Status::Busy : Status::Exists;
  }
  if (status != Status::NotFound) { return status; }
  NodeLocks locks(Access::get(source.parent.node), Access::get(destination.parent.node), Access::get(node.ref.node));
  if (!locks) { return Status::Closed; }
  status = namespace_change_status(node.ref.node); if (status != Status::Ok) { return status; }
  Changes changes;
  status = changes.add(source.parent.node, ChangeKind::DirectoryEntries);
  if (status == Status::Ok && Access::get(source.parent.node) != Access::get(destination.parent.node)) {
    status = changes.add(destination.parent.node, ChangeKind::DirectoryEntries);
  }
  if (status == Status::Ok) { status = changes.add(node.ref.node); }
  if (status != Status::Ok) { return status; }
  Mount& mount = *Access::get(source.parent.mount);
  AncestryChange topology_change(kind == NodeKind::Directory ? Access::get(node.ref.node) : nullptr);
  if (kind == NodeKind::Directory && !topology_change) { return Status::Limit; }
  CallContext context(&mount, call);
  const Status condition=begin_mutation(mount,call);
  if (condition!=Status::Ok) { return condition; }
  MutationResult result = mount.ops->rename(mount.context, Access::get(source.parent.node)->key, source.name(),
                                           Access::get(destination.parent.node)->key, destination.name(), context.value);
  changes.finish(result.changed); return changed_result(result);
}
Status stage(const ParentPath& target, Expectation expectation, const NodeRef* observed,
             u64 expected_change, Stage& out, BackendCallContext* call) {
  Lock stage_lock(Access::mutex(out)); if (!stage_lock) { return Status::Closed; }
  if (!target.parent.mount.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(target.parent.mount)->commit_mutex); if (!volume_lock) { return Status::Closed; }
  if (Access::data(out).valid() || Access::parent(Access::observation(out)).valid()) { return Status::Invalid; }
  Status status = parent_request(target, Operation::Stage);
  if (status != Status::Ok) { return status; }
  if (target.require_directory) { return Status::NotDirectory; }
  status = observe(target.parent.node, target.name(), expectation, observed, expected_change, Access::observation(out));
  if (status != Status::Ok) { return status; }
  BackendStat attrs{NodeKind::Regular, 0, 0, 0, 0644, 0, 0, 0, 0};
  u64 old_key = 0;
  if (expectation == Expectation::Present) {
    NodeStat old{};
    status = stat(*observed, old);
    if (status != Status::Ok) { drop_stage(out, call); return status; }
    old_key = old.identity.object_key; attrs.uid = old.uid; attrs.gid = old.gid; attrs.mode = old.mode;
  }
  Reserved reserved;
  status = reserve_node(target.parent.node, NodeKind::Regular, reserved.ref);
  if (status != Status::Ok) { drop_stage(out, call); return status; }
  Mount& mount = *Access::get(target.parent.mount);
  CreatedNode created{};
  CallContext context(&mount, call);
  status = mount.ops->stage(mount.context, Access::get(target.parent.node)->key, old_key, attrs, created, context.value);
  mount.discard(created.key);
  if (status == Status::Ok) {
    if (created.stat.kind != NodeKind::Regular || created.stat.size || created.stat.links ||
        created.stat.uid != attrs.uid || created.stat.gid != attrs.gid || created.stat.mode != attrs.mode) {
      if (created.key) { mount.ops->forget(mount.context, created.key, context.value.reclaim); }
      status = Status::Corrupt;
    } else { status = adopt_node(reserved.ref, created, Access::data(out), &context.value.reclaim); }
  }
  if (status != Status::Ok) { drop_stage(out, call); }
  return status;
}
IoResult read_at(const Stage& stage, u64 offset, void* buffer, u32 bytes) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return {Status::Closed, 0}; }
  if (Access::published(stage)) { return {Status::Busy, 0}; }
  return read_at(Access::data(stage), offset, buffer, bytes);
}
IoResult write_at(Stage& stage, u64 offset, const void* buffer, u32 bytes, BackendCallContext* call) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return {Status::Closed, 0}; }
  if (Access::published(stage)) { return {Status::Busy, 0}; }
  return write_at(Access::data(stage), offset, buffer, bytes, call);
}
IoResult append(Stage& stage, const void* buffer, u32 bytes, BackendCallContext* call) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return {Status::Closed, 0}; }
  if (Access::published(stage)) { return {Status::Busy, 0}; }
  return append(Access::data(stage), buffer, bytes, call);
}
Status publish(Stage& stage, BackendCallContext* call) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return Status::Closed; }
  if (!Access::data(stage).valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(Access::data(stage))->mount->commit_mutex); if (!volume_lock) { return Status::Closed; }
  DropObservation drop{call};
  Observation& locked_observation = Access::observation(stage);
  NodeLocks locks(Access::get(Access::data(stage)), Access::get(Access::parent(locked_observation)), Access::get(Access::target(locked_observation)));
  if (!locks) { return Status::Closed; }
  const NodeRef& data = Access::data(stage);
  if (!data.valid()) { return Status::BadHandle; }
  if (Access::published(stage)) { return published_unchanged(stage) ? Status::Ok : Status::Changed; }
  Observation& observation = Access::observation(stage);
  const NodeRef& parent = Access::parent(observation);
  if (!parent.valid()) { return Status::BadHandle; }
  Node* node = Access::get(data);
  if (node->mount != Access::get(parent)->mount) { return Status::CrossDevice; }
  Status status = operation_status(parent, Operation::Publish);
  if (status != Status::Ok) { return status; }
  Changes changes;
  status = changes.add(parent, ChangeKind::DirectoryEntries);
  if (status == Status::Ok) { status = changes.add(data); }
  if (status == Status::Ok && Access::target(observation).valid()) { status = changes.add(Access::target(observation),ChangeKind::Content,call ? call->retire : nullptr); }
  if (status != Status::Ok) { return status; }
  status = check_observation_locked(observation);
  if (status != Status::Ok) { return status; }
  CallContext context(node->mount, call);
  const Status condition=begin_mutation(*node->mount,call);
  if (condition!=Status::Ok) { return condition; }
  PublishResult result = node->mount->ops->publish(node->mount->context, Access::get(parent)->key,
                                                  Access::name(observation), node->key, context.value);
  const bool published = result.binding == PublishBinding::Published;
  changes.finish(result.effects || published);
  if (published) {
    if (call && call->sealPublication) { node->sealed=true; }
    Access::published(stage) = true; Access::published_change(stage) = node->change;
    drop.ref = &observation;
  }
  if ((result.binding != PublishBinding::NotPublished && !published) ||
      (published && !result.effects) || (result.status == Status::Ok && !published)) { return Status::Corrupt; }
  return result.status;
}
Status commit(Stage& stage) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return Status::Closed; }
  if (!Access::data(stage).valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(Access::data(stage))->mount->commit_mutex); if (!volume_lock) { return Status::Closed; }
  if (!Access::published(stage)) { return Status::Again; }
  if (!published_unchanged(stage)) { return Status::Changed; }
  Status status = operation_status(Access::data(stage), Operation::Commit);
  if (status != Status::Ok) { return status; }
  if (Access::durable(stage)) { return Status::Ok; }
  status = commit_volume(*Access::get(Access::data(stage)), Access::commit_sequence(stage));
  if (status == Status::Ok) { Access::durable(stage) = true; }
  return status;
}
Status commit(const NodeRef& directory, u64& sequence) {
  if (!directory.valid()) { return Status::BadHandle; }
  Lock volume_lock(Access::get(directory)->mount->commit_mutex); if (!volume_lock) { return Status::Closed; }
  Status status = operation_status(directory, Operation::Commit);
  if (status != Status::Ok) { return status; }
  const Node& node = *Access::get(directory);
  return node.kind == NodeKind::Directory ? commit_volume(node, sequence) : Status::NotDirectory;
}
Status stage_info(const Stage& stage, StageInfo& out) {
  Lock stage_lock(Access::mutex(stage)); if (!stage_lock) { return Status::Closed; }
  Node* node = Access::get(Access::data(stage));
  if (!node) { return Status::BadHandle; }
  out = {{node->mount->id, node->key}, Access::published_change(stage), Access::published(stage), Access::durable(stage), Access::commit_sequence(stage)};
  return Status::Ok;
}
void release(Stage& stage) {
  release(Access::observation(stage)); release(Access::data(stage));
  Access::published_change(stage) = 0; Access::published(stage) = false; Access::durable(stage) = false;
  Access::commit_sequence(stage) = 0;
}
void release(Stage& stage, ReclaimSink& sink) {
  release(Access::observation(stage), sink); release(Access::data(stage), sink);
  Access::published_change(stage) = 0; Access::published(stage) = false; Access::durable(stage) = false;
  Access::commit_sequence(stage) = 0;
}
}

namespace vfs {
IoResult read_at(const NodeRef& ref, u64 offset, void* buffer, u32 bytes) {
  detail::NodeLocks locks(detail::Access::get(ref)); if (!locks) { return {Status::Closed, 0}; }
  return read_locked(ref, offset, buffer, bytes);
}
IoResult write_at(const NodeRef& ref, u64 offset, const void* buffer, u32 bytes, BackendCallContext* call) {
  if (!ref.valid()) { return {Status::BadHandle, 0}; }
  detail::Lock volume_lock(detail::Access::get(ref)->mount->commit_mutex); if (!volume_lock) { return {Status::Closed, 0}; }
  detail::NodeLocks locks(detail::Access::get(ref)); if (!locks) { return {Status::Closed, 0}; }
  return write_locked(ref, offset, buffer, bytes, WriteIntent::Positioned, call);
}
}
