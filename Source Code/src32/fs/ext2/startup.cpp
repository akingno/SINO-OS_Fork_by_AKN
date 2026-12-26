#include "startup.h"
#ifndef SINO_VFS_HOST
#include "../memory_device.h"
#include "../../boot-ramdisk.h"
#include "../../vfs/authority.h"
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
  if (s == Status::Ok) { s = register_backend(operations(),&state.system,true,state.system_mount); }
  if (s == Status::Ok) {
    s = attach_root(state.system_mount);
    if (s != Status::Ok) { unregister_backend(state.system_mount); }
  }
  if (s != Status::Ok) { close(state.system); return s; }
  s = check_path("/boot",5,NodeKind::Directory);
  if (s == Status::Ok) { s = check_path("/home/user",10,NodeKind::Directory); }
  const char* programs[] = {"/boot/conhost.snx","/boot/gsh.snx","/boot/gcmd.snx"};
  for (const char* program : programs) {
    if (s != Status::Ok) { break; }
    u32 length = 0; while (program[length]) { ++length; }
    s = check_path(program,length,NodeKind::Regular);
  }
  if (s != Status::Ok) { Status rollback = release_startup(claims,state); return rollback == Status::Ok ? s : rollback; }
  PathRef covered; s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/home",5},covered);
  if (s == Status::Ok) { s = mount(inventory,policy,claims,state.data,&covered,&boot); }
  if (s == Status::NotFound && boot.other_label) s = Status::BadLabel;
  release(covered);
  if (s == Status::Ok) { s = workspace(state.data.selected.view.readonly()); }
  state.data_status = s;
  if (s != Status::Ok) { Status rollback = release_data(claims,state.data); if (rollback != Status::Ok) { return rollback; } }
  return Status::Ok;
}
#ifndef SINO_VFS_HOST
namespace {
Startup running;
block::MemoryDevice boot_memory;
u32 candidates;
SystemSource trusted;
struct TrustedProgram { const char* path; NodeRef node; };
TrustedProgram programs[] = {{"/boot/conhost.snx",{}},{"/boot/probe.snx",{}},{"/boot/memv2.snx",{}},{"/boot/fstest.snx",{}},{"/boot/reclaim.snx",{}},{"/boot/poltest.snx",{}}};
}
void initialize_startup() {
  block::Device device; block::Volume system;
  const auto& handoff = boot_handoff();
  if (handoff.address != RAMDISK_BASE || handoff.bytes < 4096 ||
      handoff.bytes > BOOT_SYSTEM_LIMIT || (handoff.bytes & 4095))
    panic("Invalid boot volume range",handoff.address,handoff.bytes);
  const u8* bytes = reinterpret_cast<const u8*>(handoff.address);
  for (u32 i=0; i<16; ++i)
    if (bytes[1024+104+i] != handoff.uuid[i]) panic("System UUID mismatch",i,0);
  Status s = boot_memory.initialize(bytes,handoff.bytes,0x53595354454dull,device);
  if (s == Status::Ok) { s = block::boot_system_volume(device,system); }
  volume::Policy policy; policy.candidate_mask = &candidates; policy.allow_raw = true; policy.readonly = false;
#ifdef SINO_EXT2_READONLY
  policy.readonly = true;
#endif
#ifdef SINO_EXT2_UUID
  const char* uuid = SINO_EXT2_UUID;
  for (u32 i=0;i<16;++i) { auto digit=[](char c)->u8{return (u8)(c<='9'?c-'0':c-'a'+10);};policy.expected.bytes[i]=(u8)(digit(uuid[2*i])*16+digit(uuid[2*i+1])); }
  policy.mode = volume::SelectionMode::MatchUuid;
#endif
  if (s == Status::Ok) { s = prepare_startup(system,volume::ata_inventory(),policy,volume::runtime_claims(),running); }
  if (s != Status::Ok) { panic("EXT2 system startup",(u32)s,0); }
  PathRef boot; s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/boot",5},boot);
  if (s == Status::Ok) { s = configure_system_source(boot,{"conhost.snx",11},trusted); }
  release(boot);
  if (s != Status::Ok) { panic("EXT2 system authority",(u32)s,0); }
  // Resolve privileged identities once, before exposing any caller. The root is
  // immutable; each retained node pins the configured mount for boot lifetime.
  for (auto& program : programs) {
    PathRef resolved; const char* name = program.path + 6;
    s = resolve_system_program(trusted,{name,strlen(name)},streq(name,"conhost.snx")?SystemProgram::ConsoleHost:SystemProgram::Program,resolved);
    if (s == Status::Ok) { s = retain(resolved.node,program.node); }
    release(resolved);
    if (s != Status::Ok && s != Status::NotFound) { panic("EXT2 program identity",(u32)s,0); }
  }
  ext2_boot_status = (i32)running.data_status;
  pr_debug("EXT2 system root ready; data status=");pr_debug_hex((u32)running.data_status);pr_debug("\n");
}
u32 workspace_candidates() { return candidates; }
int workspace_status(){return (int)running.data_status;}
bool system_node(const NodeRef& file) { NodeStat st{};return stat(file,st)==Status::Ok&&st.readonly&&st.identity.mount_id==mount_identity(running.system_mount); }
bool trusted_program(const NodeRef& file,const char* absolute) {
  for (const auto& program : programs) {
    if (!streq(absolute,program.path) || !program.node.valid()) { continue; }
    NodeStat a{},b{};
    return stat(file,a)==Status::Ok && stat(program.node,b)==Status::Ok &&
      a.identity.mount_id==b.identity.mount_id && a.identity.object_key==b.identity.object_key;
  }
  return false;
}
#endif
}
