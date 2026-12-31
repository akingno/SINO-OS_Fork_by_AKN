#include "startup.h"
#if PAVONIS_HP
#include "../../disk.h"
#include "write_internal.h"
#endif
#ifndef PAVONIS_VFS_HOST
#include "../memory_device.h"
#include "../../vfs/cached_read.h"
#include "../../boot-handoff.h"
#include "../../vfs/authority.h"
#include "../../vfs/installed.h"
#include "../../lib/kstring.h"
#include "../../panic.h"
#include "../../klog.h"
#endif
namespace fs::ext2 {
namespace {
Status check_path(const char* text, u32 length, NodeKind kind) {
  PathRef path; Status s = resolve(ResolveMode::KernelAbsolute, nullptr, {text,length}, path);
  NodeStat info{};
  if (s == Status::Ok) { s = stat(path.node, info); }
  if (s == Status::Ok && info.kind != kind) { s = kind == NodeKind::Directory ? Status::NotDirectory : Status::Invalid; }
  release(path); return s;
}
Status release_data(volume::Claims& claims, Mounted& data) {
  if (!data.mount.valid()) { return Status::Ok; }
  Status s = detach_mount(data.mount); if (s != Status::Ok) { return s; }
  s = unregister_backend(data.mount); if (s != Status::Ok) { return s; }
  close(data.filesystem); s = claims.release(data.selected.claim); data.selected = {}; return s;
}
Status workspace(bool readonly) {
  Status s = check_path("/home/user",10,NodeKind::Directory);
  if (s != Status::NotFound || readonly) { return s; }
  ParentPath parent; NodeReservation reservation; NodeRef created;
  s = resolve_parent(ResolveMode::KernelAbsolute,nullptr,{"/home/user",10},parent);
  if (s == Status::Ok) { s = reserve_node(parent.parent.node,NodeKind::Directory,reservation); }
  if (s == Status::Ok) { s = create(parent,NodeKind::Directory,reservation,created); }
  if (s == Status::Ok) { u64 sequence = 0; s = commit(parent.parent.node,sequence); }
  release(created); release(reservation); release(parent); return s;
}
}
Status release_startup(volume::Claims& claims, Startup& state) {
  Status s = release_data(claims,state.data); if (s != Status::Ok) { return s; }
  if (state.system_mount.valid()) {
    s = detach_mount(state.system_mount); if (s != Status::Ok) { return s; }
    s = unregister_backend(state.system_mount); if (s != Status::Ok) { return s; }
    close(state.system);
  }
  return Status::Ok;
}
Status prepare_startup(const block::Volume& system, const volume::Inventory& inventory,
                       const volume::Policy& policy, volume::Claims& claims, Startup& state) {
  if (!system.valid() || !system.readonly() || state.system.groups || state.system_mount.valid() ||
      state.data.mount.valid() || state.data.selected.claim) { return Status::Invalid; }
  BootVolumes boot;
  Status s = open(system,state.system,&boot);
  if (s == Status::Ok) {
    boot.system = state.system.uuid;
    if (!volume::valid_uuid(boot.system)) { close(state.system); return Status::Corrupt; }
  }
  if (s == Status::Ok) {
    CachedRead reader = nullptr;
#ifndef PAVONIS_VFS_HOST
    reader = vfs::read_cached;
#endif
    s = register_backend(operations(), &state.system, true, state.system_mount, true, reader);
  }
  if (s == Status::Ok) {
    s = attach_root(state.system_mount);
    if (s != Status::Ok) { unregister_backend(state.system_mount); }
  }
  if (s != Status::Ok) { close(state.system); return s; }
  s = check_path("/boot",5,NodeKind::Directory);
  if (s == Status::Ok) { s = check_path("/home/user",10,NodeKind::Directory); }
  const char* programs[] = {"/boot/conhost.xqtb","/boot/pvsh.xqtb","/boot/gcmd.xqtb"};
  for (const char* program : programs) {
    if (s != Status::Ok) { break; }
    u32 length = 0; while (program[length]) { ++length; }
    s = check_path(program,length,NodeKind::Regular);
  }
  if (s != Status::Ok) { Status rollback = release_startup(claims,state); return rollback == Status::Ok ? s : rollback; }
#if PAVONIS_HP
  if (!disk_hp_ready()) {
    switch(disk_hp_issue()) {
      case HpIssue::Missing: state.data_status=Status::NotFound; break;
      case HpIssue::Io: state.data_status=Status::Io; break;
      case HpIssue::Memory: state.data_status=Status::NoMemory; break;
      case HpIssue::Label: state.data_status=Status::BadLabel; break;
      case HpIssue::Dirty: state.data_status=Status::Corrupt; break;
      default: state.data_status=Status::NotSupported; break;
    }
    return Status::Ok;
  }
#elif PAVONIS_RAM_ONLY
  // The immutable root already supplied /home/user. Never enumerate data media.
  state.data_status = Status::ReadOnly;
  return Status::Ok;
#endif
  PathRef covered; s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/home",5},covered);
  if (s == Status::Ok) { s = mount(inventory,policy,claims,state.data,&covered,&boot); }
  if (s == Status::NotFound && boot.other_label) s = Status::BadLabel;
  release(covered);
  if (s == Status::Ok) { s = workspace(state.data.selected.view.readonly()); }
  state.data_status = s;
  if (s != Status::Ok) { Status rollback = release_data(claims,state.data); if (rollback != Status::Ok) { return rollback; } }
  return Status::Ok;
}
#ifndef PAVONIS_VFS_HOST
namespace {
Startup running;
block::MemoryDevice boot_memory;
u32 candidates;
SystemSource trusted;
struct TrustedProgram { const char* path; NodeRef node; FileIdentity identity{}; };
TrustedProgram programs[] = {{"/boot/conhost.xqtb",{}},{"/boot/probe.xqtb",{}},{"/boot/imageprobe.xqtb",{}},{"/boot/fstest.xqtb",{}},{"/boot/reclaim.xqtb",{}},{"/boot/poltest.xqtb",{}}
#ifdef PAVONIS_SHELL_BRIDGE
  ,{"/boot/elf-data.xqtb",{}},{"/boot/pipetest.xqtb",{}}
#endif
};
}
// Limit resolution to the disk whose complete MBR matched the BIOS copy.
// discover validates every partition before either mount can become writable.
static Status boot_volume(block::Volume& system) {
  const auto& boot = boot_handoff();
  block::Device device;
  if (boot.slot == 0xffffffffu) {
    pr_debug("EXT2 BIOS memory root\n");
    Status s = boot_memory.initialize(reinterpret_cast<const u8*>(boot.address),
                                      boot.bytes,0x53595354454dull,device);
    return s == Status::Ok ? block::boot_system_volume(device,system) : s;
  }
#if PAVONIS_RAM_ONLY
  return Status::Invalid;
#endif
  pr_debug("EXT2 ATA demand root slot="); pr_debug_hex(boot.slot); pr_debug("\n");
  Status s = block::ata_device(boot.slot,device);
  if (s != Status::Ok) return s;
  volume::Layout layout;
  s = volume::discover(device,false,layout);
  if (s != Status::Ok) return s;
  for (u32 i=0; i<layout.count; ++i) {
    const auto& p = layout.partitions[i];
    if (p.index == 1 && p.start == BOOT_SYSTEM_START_SECTOR && p.type == 0x83)
      return block::Volume::create(device,p.start,p.sectors,true,block::VolumePurpose::Filesystem,system);
  }
  return Status::NotFound;
}
void initialize_startup() {
  block::Volume system;
  Status s = boot_volume(system);
  const auto& boot_info = boot_handoff();
  BootVolumes identity;
  volume::ProbeInfo info;
  if (s == Status::Ok) s = inspect(&identity,system,info);
  if (s != Status::Ok || !info.has_uuid || info.format_bytes != boot_info.bytes)
    panic("System partition missing or invalid",(u32)s,boot_info.slot);
  for (u32 i=0; i<16; ++i)
    if (info.uuid.bytes[i] != boot_info.uuid[i]) panic("System UUID mismatch",i,boot_info.slot);
  volume::Policy policy; policy.candidate_mask = &candidates; policy.allow_raw = true; policy.readonly = false;
#ifdef PAVONIS_EXT2_READONLY
  policy.readonly = true;
#endif
#ifdef PAVONIS_EXT2_UUID
  const char* uuid = PAVONIS_EXT2_UUID;
  for (u32 i=0;i<16;++i) { auto digit=[](char c)->u8{return (u8)(c<='9'?c-'0':c-'a'+10);};policy.expected.bytes[i]=(u8)(digit(uuid[2*i])*16+digit(uuid[2*i+1])); }
  policy.mode = volume::SelectionMode::MatchUuid;
#endif
#if PAVONIS_RAM_ONLY
#if PAVONIS_HP
  auto inventory=volume::ata_inventory();
  inventory.count=1;
  policy.allow_raw=false;
  policy.required_partition=2;
#else
  const volume::Inventory inventory{};
#endif
  pr_debug("EXT2 handoff slot="); pr_debug_hex(boot_info.slot);
  pr_debug(" base="); pr_debug_hex(boot_info.address);
  pr_debug(" bytes="); pr_debug_hex(boot_info.bytes); pr_debug("\n");
  pr_debug("EXT2 system uuid=");
  for (u32 i = 0; i < 16; ++i) {
    const char* hex = "0123456789abcdef";
    char pair[] = {hex[boot_info.uuid[i] >> 4],hex[boot_info.uuid[i] & 15],0};
    pr_debug(pair);
  }
  pr_debug("\n");
#else
  const auto inventory = volume::ata_inventory();
#endif
  s = prepare_startup(system,inventory,policy,volume::runtime_claims(),running);
  if (s != Status::Ok) { panic("EXT2 system startup",(u32)s,0); }
  PathRef boot; s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/boot",5},boot);
  if (s == Status::Ok) { s = configure_system_source(boot,{"conhost.xqtb",12},trusted); }
  release(boot);
  if (s != Status::Ok) { panic("EXT2 system authority",(u32)s,0); }
  // Resolve privileged identities once, before exposing any caller. The root is
  // immutable; each retained node pins the configured mount for boot lifetime.
  for (auto& program : programs) {
    PathRef resolved; const char* name = program.path + 6;
    s = resolve_system_program(trusted,{name,strlen(name)},streq(name,"conhost.xqtb")?SystemProgram::ConsoleHost:SystemProgram::Program,resolved);
    if (s == Status::Ok) { s = retain(resolved.node,program.node); }
    if (s == Status::Ok) {
      NodeStat st{};
      s = stat(program.node,st);
      if (s != Status::Ok) panic("EXT2 trusted program stat",(u32)s,0);
      program.identity = st.identity;
    }
    release(resolved);
    if (s != Status::Ok && s != Status::NotFound) { panic("EXT2 program identity",(u32)s,0); }
  }
#if defined(PAVONIS_SHELL_BRIDGE) || PAVONIS_REMOTE
  if (running.data_status == Status::Ok) {
    s = vfs::installed::initialize(running.data.mount);
    if (s != Status::Ok) { KLOG_WARNING("ext2","installed-disabled","status",(i32)s); }
  }
#endif
  ext2_boot_status = (i32)running.data_status;
#if PAVONIS_RAM_ONLY && !PAVONIS_HP
  pr_debug("EXT2 data discovery disabled; read-only workspace\n");
#else
  if (running.data_status != Status::Ok)
    KLOG_WARNING("ext2","readonly-workspace","status",ext2_boot_status);
#endif
  pr_debug("EXT2 system root ready; data status=");pr_debug_hex((u32)running.data_status);pr_debug("\n");
}
#if PAVONIS_HP
bool finish_hp() {
  if (!disk_hp_safe()) return false;
  if (!running.data.mount.valid()) return !disk_hp_ready();
  auto& f=running.data.filesystem;
  if (!f.writer || running.data_status!=Status::Ok) return false;
  PathRef path;
  u64 sequence=0;
  Status s=resolve(ResolveMode::KernelAbsolute,nullptr,{"/home",5},path);
  if (s==Status::Ok) s=commit(path.node,sequence);
  release(path);
  const auto& w=f.writer->session;
  return s==Status::Ok && sequence && w.state==write::State::Clean &&
         !w.private_inodes && !w.unlinked_pins && !w.reclaim_tasks && !w.repair_records &&
         (f.state&3)==1 && disk_hp_safe();
}
#endif
#if PAVONIS_REMOTE
// Advisory only. The allocator still decides on every write. Leave room
// for directory growth, indirect blocks and one equally large future copy.
u64 install_capacity() {
  auto& f = running.data.filesystem;
  if (!vfs::installed::ready() || running.data_status != Status::Ok || !f.writer ||
      write::access(f.writer->session) != Status::Ok) { return 0; }
  u8 counters[20];
  auto r = f.volume.read(1024,counters,sizeof(counters));
  if (r.status != Status::Ok || r.bytes != sizeof(counters) || write::r32(counters+16) < 2) { return 0; }
  u32 blocks = write::r32(counters+12), reserved = write::r32(counters+8);
  if (blocks <= reserved || blocks-reserved <= 16) { return 0; }
  return (u64)(blocks-reserved-16)*f.block_size*63/128;
}
#endif
u32 workspace_candidates() { return candidates; }
int workspace_status(){return (int)running.data_status;}
// The executable source pins the node and obtained this snapshot at open.
// Never call stat here: the caller may already have published a live child.
bool system_node(const NodeStat& file) {
  return file.readonly && file.identity.mount_id == mount_identity(running.system_mount);
}
bool trusted_program(const NodeStat& file,const char* absolute) {
  for (const auto& program : programs) {
    if (program.node.valid() && streq(absolute,program.path))
      return file.readonly && file.identity == program.identity;
  }
  return false;
}
#endif
}
