#include "test_fixture.h"
#ifdef SINO_SHELL_BRIDGE
#include "backend.h"
#include "volume.h"
#include "open_file.h"
#include "../api.h"
#include "../kernel.h"
#include "../klog.h"
#include "../panic.h"
#include "../mm/kmalloc.h"
#include "../task/task.h"

extern "C" { vfs::fixture::Stats vfs_fixture_stats; }
namespace vfs::fixture {
namespace {
constexpr char Magic[16] = "SINO-VFS-QA1";
constexpr u64 FileKey = 0x100000002ull, FailureKey = 0x100000003ull;
constexpr u32 BufferCount = 257;
struct Header { char magic[16]; u32 version, scenario, role; volume::Uuid uuid; };
static_assert(sizeof(Header) == 44, "private fixture header");
struct Resources { void* buffers[BufferCount]; u32 count; };
volume::Selected selected;
MountRef mount;
OpenFile* opened;
Resources* resources;
u32 release_cursor, last_tick;
bool detached;
BackendOps operations;
Stats& stats = vfs_fixture_stats;
void require(bool ok) { if (!ok) { panic("VFS fixture invariant", stats.state, stats.rounds); } }
void ok(Status status) { require(status == Status::Ok); }
bool equal(const char* a, const char* b, u32 bytes) {
  for (u32 i = 0; i < bytes; ++i) { if (a[i] != b[i]) { return false; } } return true;
}
bool header(const fs::block::Volume& view, Header& out) {
  auto read = view.read(VFS_FIXTURE_HEADER_OFFSET, &out, sizeof(out));
  return read.status == Status::Ok && read.bytes == sizeof(out) && equal(out.magic, Magic, sizeof(Magic)) &&
      out.version == VFS_FIXTURE_VERSION && (out.role == 1 || out.role == 2) && out.scenario <= 3;
}
Status probe(void*, const fs::block::Volume& view, volume::ProbeInfo& info) {
  Header value{};
  if (!header(view, value)) { return Status::NotFound; }
  info = {value.scenario == 2 && value.role == 1 ? volume::FilesystemKind::Unknown : volume::FilesystemKind::Ext2,
      true, value.uuid, view.capacity_bytes()};
  return Status::Ok;
}
BackendStat attributes(u64 key) {
  return {key == 1 ? NodeKind::Directory : NodeKind::Regular, key == 1 ? 0u : VFS_FIXTURE_DATA_BYTES,
      0, 0, key == 1 ? 0755u : 0644u, 1, 0, 0, 0, key == 1 ? 0u : VFS_FIXTURE_DATA_BYTES};
}
Status backend_root(void*, u64& key) { key = 1; return Status::Ok; }
Status backend_load(void*, u64 key, BackendStat& out) {
  if (key == FailureKey) {
    void* scratch = kzalloc(64); require(scratch != nullptr); kfree(scratch);
    ++stats.failed_gets; return Status::NoMemory;
  }
  if (key != 1 && key != FileKey) { return Status::NotFound; }
  ++stats.pins; out = attributes(key); return Status::Ok;
}
void backend_forget(void*, u64, ReclaimSink&) { require(stats.pins != 0); --stats.pins; }
Status backend_stat(void*, u64 key, BackendStat& out) { out = attributes(key); return Status::Ok; }
Status backend_lookup(void*, u64 parent, Name name, u64& key) {
  if (parent != 1) { return Status::NotDirectory; }
  if (name.length == 8 && equal(name.bytes, "sentinel", 8)) { key = FileKey; return Status::Ok; }
  if (name.length == 7 && equal(name.bytes, "failure", 7)) { key = FailureKey; return Status::Ok; }
  return Status::NotFound;
}
IoResult backend_read(void*, u64 key, u64 offset, void* data, u32 bytes) {
  if (key != FileKey || offset > VFS_FIXTURE_DATA_BYTES || bytes > VFS_FIXTURE_DATA_BYTES - offset) { return {Status::Invalid, 0}; }
  return selected.view.read(VFS_FIXTURE_DATA_OFFSET + offset, data, bytes);
}
CleanupProgress cleanup_step(void* context, u32& cursor, mm::MaintenanceBudget& budget) {
  auto& job = *static_cast<Resources*>(context);
  if (cursor < job.count) {
    if (!budget.available(2)) { return {Status::Ok, false, 2}; }
    budget.take(mm::MaintenanceWork::Validate); budget.take(mm::MaintenanceWork::Unmap);
    require(job.buffers[cursor] != nullptr); kfree(job.buffers[cursor]); job.buffers[cursor++] = nullptr;
    --stats.buffers; ++stats.freed;
  }
  return {Status::Ok, cursor == job.count};
}
void cleanup_finish(void* context) {
  require(!stats.buffers && context == resources); kfree(context); resources = nullptr; ++stats.cleanup_finished;
}
void cleanup_failed(void*, Status error) {
  // This fixed script never returns an error. A broken fixture invariant is a
  // failed VM test, never a successful cleanup or an unbounded device retry.
  panic("VFS fixture cleanup failed", (u32)error, release_cursor);
}
}
void initialize() {
  stats.size = sizeof(stats); stats.version = 1; last_tick = ~0u;
  PathRef existing;
  Status root_status = namespace_root(existing);
  release(existing);
  // A failed load of an existing root is not an empty namespace. In
  // particular, OOM/I/O failure must not reach a second attach_root assertion.
  if (root_status != Status::NotFound) {
    pr_debug("VFS fixture skipped: root present or unavailable\n"); return;
  }
  Header control{}; bool enabled = false;
  for (u32 index = 0; index < 2; ++index) {
    u32 slot = index ? 3 : 1;
    fs::block::Device device; fs::block::Volume view;
    if (fs::block::ata_device(slot, device) != Status::Ok ||
        fs::block::Volume::create(device, 0, device.sectors, true, fs::block::VolumePurpose::Fixture, view) != Status::Ok) { continue; }
    if (header(view, control) && control.role == 2) { enabled = true; break; }
  }
  if (!enabled) { return; }
  stats.scenario = control.scenario;
  // Purpose-conflict script owns both fixture intervals before selection. This
  // is fixed test setup, not a user command or a second mount registry.
  u64 blocked[3]{}; u32 count = 0;
  if (control.scenario == 3) {
    for (u32 index = 0; index < 3; ++index) {
      u32 slot = index == 2 ? 3 : index;
      fs::block::Device device; fs::block::Volume view;
      if (fs::block::ata_device(slot, device) != Status::Ok) { continue; }
      ok(fs::block::Volume::create(device, 0, device.sectors, true, fs::block::VolumePurpose::Fixture, view));
      Status claimed = volume::runtime_claims().acquire(view, blocked[count]);
      if (claimed == Status::Ok) { ++count; } else { require(claimed == Status::Busy); }
    }
  }
  volume::Policy policy; policy.mode = volume::SelectionMode::MatchUuid;
  policy.allow_raw = true; policy.expected.bytes[0] = 0x41;
  Status status = volume::select(volume::ata_inventory(), {nullptr, probe}, policy, volume::runtime_claims(), selected);
  for (u32 i = 0; i < count; ++i) { ok(volume::runtime_claims().release(blocked[i])); }
  stats.selection = (i32)status;
  if (status != Status::Ok) {
    require(!selected.claim && !selected.view.valid()); stats.state = (u32)State::Rejected;
    pr_debug("VFS FIXTURE selection rejected\n"); return;
  }
  require(control.scenario == 0 && selected.view.readonly()); stats.device = (u32)selected.view.device_identity();
  operations.root = backend_root; operations.load = backend_load; operations.forget = backend_forget;
  operations.stat = backend_stat; operations.lookup = backend_lookup; operations.read_at = backend_read;
  ok(register_backend(operations, nullptr, true, mount)); ok(attach_root(mount));
  PathRef file, failed;
  ok(resolve(ResolveMode::KernelAbsolute, nullptr, {"/sentinel", 9}, file));
  u8 bytes[VFS_FIXTURE_DATA_BYTES]; auto io = read_at(file.node, 0, bytes, sizeof(bytes));
  ok(io.status); require(io.bytes == sizeof(bytes));
  for (u32 i = 0; i < sizeof(bytes); ++i) { require(bytes[i] == (u8)(i * 37 + 11)); }
  stats.read_bytes = io.bytes;
  require(resolve(ResolveMode::KernelAbsolute, nullptr, {"/failure", 8}, failed) == Status::NoMemory && !failed.node.valid());
  resources = static_cast<Resources*>(kzalloc(sizeof(Resources))); require(resources != nullptr);
  for (u32 i = 0; i < BufferCount; ++i) {
    resources->buffers[i] = kzalloc(64); require(resources->buffers[i] != nullptr); ++resources->count; ++stats.buffers;
  }
  OpenCleanup cleanup{resources, cleanup_step, cleanup_finish, cleanup_failed};
  ok(allocate_open_file(BindingKind::File, FS_READ, cleanup, {}, opened));
  ReservedOpen reservation; ok(open_file_reservation(*opened, 1, reservation)); ok(retain(file.node, *reservation.file));
  require(publish_open_file(*opened)); release(file); close_open_file(opened);
  require(detach_mount(mount) == Status::Busy); stats.dispatch_start = process_switches;
  stats.state = (u32)State::Waiting; pr_debug("VFS FIXTURE read pass; cleanup waiting for user dispatch\n");
}
bool hasWork(u32 now) {
  return (stats.state == (u32)State::Cleaning ||
      (stats.state == (u32)State::Waiting && process_switches > stats.dispatch_start)) && now != last_tick;
}
void service(mm::MaintenanceBudget& budget) {
  if (!hasWork(ticks) || !budget.available(20)) { return; }
  if (stats.state == (u32)State::Waiting) { stats.dispatch_start = process_switches; stats.state = (u32)State::Cleaning; }
  last_tick = ticks; ++stats.rounds;
  Status error = Status::Ok;
  if (opened && !release_open_file_step(opened, release_cursor, budget, error)) { return; }
  stats.cleanup_error = (u32)error;
  if (!budget.available(20)) { return; }
  require(error == Status::Ok && !resources && !stats.buffers && stats.freed == BufferCount);
  if (stats.pins) { return; }
  budget.take(mm::MaintenanceWork::Validate, 18); budget.take(mm::MaintenanceWork::Reference); budget.take(mm::MaintenanceWork::Unmap);
  if (!detached) {
    const Status status = detach_mount(mount);
    if (status == Status::Busy) { return; }
    ok(status); detached = true;
  }
  const Status status = unregister_backend(mount);
  if (status == Status::Busy) { return; }
  ok(status); ok(volume::runtime_claims().release(selected.claim)); selected = {};
  PathRef absent; require(namespace_root(absent) == Status::NotFound);
  stats.dispatch_end = process_switches; require(stats.dispatch_end > stats.dispatch_start + 1);
  stats.state = (u32)State::Done; pr_debug("VFS FIXTURE cleanup done; namespace and claim released\n");
}
}
#endif
