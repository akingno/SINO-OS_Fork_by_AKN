#include "installed.h"
#if defined(PAVONIS_SHELL_BRIDGE) || PAVONIS_REMOTE
#include "internal.h"
#include "../lib/kstring.h"
#include "../lib/sha256.h"
#include "../mm/kmalloc.h"
#include "../task/xqtb.h"

namespace vfs::installed {
namespace {
using namespace detail;
struct Version {
  Version* next;
  NodeRef backing;
  u64 key, size, allocation;
  u8 digest[32];
  char name[32];
  bool active, retired, pinned, unlinked;
#if PAVONIS_REMOTE
  InstallManifest op;
#endif
};
MountRef view;
NodeRef directory;
u64 data_id;
Version* first;
Version* last;
Mutex installer;

// Stable keys are operation ordinals plus one. Selection changes affect
// lookup only. Captured handles and running processes pin the old view.
Version* find(u64 key) {
  for (Version* v = first; v; v = v->next) {
    if (v->key == key) { return v; }
  }
  return nullptr;
}
Status root_cb(void*, u64& key) { key = 1; return Status::Ok; }
void forget_cb(void*, u64 key, ReclaimSink& sink) {
  if (key==1) { return; }
  Version* v=find(key);
  if (v) {
    v->pinned=false;
    if (v->unlinked) { release(v->backing,sink); }
  }
}
Status stat_cb(void*, u64 key, BackendStat& out) {
  out = {};
  if (key == 1) {
    out.kind = NodeKind::Directory;
    out.mode = 0555;
    out.links = 2;
    return Status::Ok;
  }
  Version* v = find(key);
  if (!v || !v->backing.valid()) { return Status::NotFound; }
  out.kind = NodeKind::Regular;
  out.mode = 0555;
  out.links = 1;
  out.size = v->size;
  out.allocated_bytes = v->allocation;
  return Status::Ok;
}
Status load_cb(void* ctx,u64 key,BackendStat& st) {
  Status s=stat_cb(ctx,key,st);
  if (s==Status::Ok && key!=1) { find(key)->pinned=true; }
  return s;
}
Status lookup_cb(void*, u64 parent, Name name, u64& key) {
  if (parent != 1) { return Status::NotDirectory; }
  for (Version* v = first; v; v = v->next) {
    if (!v->active || strlen(v->name) != name.length) { continue; }
    u32 i = 0;
    while (i < name.length && name.bytes[i] == v->name[i]) { ++i; }
    if (i == name.length) { key = v->key; return Status::Ok; }
  }
  return Status::NotFound;
}
Status iterate_cb(void*, u64 parent, u64 cookie, DirectorySink& sink) {
  if (parent != 1) { return Status::NotDirectory; }
  Version* v = cookie ? find(cookie) : nullptr;
  if (cookie && !v) { return Status::Again; }
  for (v = v ? v->next : first; v; v = v->next) {
    if (!sink.scan(sizeof(Version))) { return Status::Ok; }
    if (!v->active) {
      if (!sink.skip(v->key)) { return Status::Ok; }
    } else if (!sink.emit(v->key,v->key,NodeKind::Regular,{v->name,strlen(v->name)})) { return Status::Ok; }
  }
  sink.end();
  return Status::Ok;
}
IoResult read_cb(void*, u64 key, u64 offset, void* buffer, u32 count) {
  Version* v = find(key);
  if (!v) { return {Status::NotFound,0}; }
  // No recursive VFS locking. The sealed inode is pinned on the ext2 data
  // mount and cannot acquire another writer or be reclaimed.
  Node* n = Access::get(v->backing);
  return n->mount->ops->read_at(n->mount->context,n->key,offset,buffer,count);
}
constexpr BackendOps ops = {root_cb,load_cb,forget_cb,stat_cb,lookup_cb,iterate_cb,read_cb,
                           nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr};

Status available(const char* base, const char* name) {
  PathRef dir;
  Status s = resolve(ResolveMode::KernelAbsolute,nullptr,{base,strlen(base)},dir);
  if (s != Status::Ok) { return s; }
  NodeRef existing;
  s = lookup(dir.node,{name,strlen(name)},existing);
  release(existing);
  release(dir);
  if (s == Status::NotFound) { return Status::Ok; }
  return s == Status::Ok ? Status::Exists : s;
}
Status check_name(Name app, Version& v) {
  if (!app.bytes || !app.length || app.length > sizeof(v.name)-sizeof(".xqtb")) { return Status::Invalid; }
  for (u32 i = 0; i < app.length; ++i) {
    char c = app.bytes[i];
    if (!(c >= 'a' && c <= 'z') && !(i && ((c >= '0' && c <= '9') || c == '-' || c == '_'))) {
      return Status::Invalid;
    }
    v.name[i] = c;
  }
  const char* reserved[] = {"con","prn","aux","nul","entry","runtime","all"};
  for (const char* word : reserved) {
    if (streq(v.name,word)) { return Status::Invalid; }
  }
  if (app.length == 4 && v.name[3] >= '1' && v.name[3] <= '9') {
    char digit = v.name[3];
    v.name[3] = 0;
    if (streq(v.name,"com") || streq(v.name,"lpt")) { return Status::Invalid; }
    v.name[3] = digit;
  }
  memcpy(v.name+app.length,".xqtb",sizeof(".xqtb"));
  Status s = available("/boot",v.name);
  if (s == Status::Ok) { s = available("/apps",v.name); }
#ifdef PAVONIS_SHELL_BRIDGE
  if (s == Status::Ok) { s = available("/installed",v.name); }
#endif
  return s;
}
__attribute__((noinline)) Status verify(const Approval& approval, Version& v, u8* page) {
  Sha256 hash;
  for (u64 offset = 0; offset < approval.bytes;) {
    u64 left = approval.bytes-offset;
    u32 count = left < xqtb::Page ? (u32)left : xqtb::Page;
    IoResult r = read_at(v.backing,offset,page,count);
    if (r.status != Status::Ok) { return r.status; }
    if (r.bytes != count) { return Status::Io; }
    xqtb::Image image;
    if (!offset && !xqtb::validate(page,count,approval.bytes,image)) { return Status::Invalid; }
    hash.add(page,count);
    offset += count;
  }
  hash.finish(v.digest);
  for (u32 i = 0; i < sizeof(v.digest); ++i) {
    if (v.digest[i] != approval.sha256[i]) { return Status::Denied; }
  }
  return Status::Ok;
}
Status activate(Stage& stage, Version& v) {
  Node* file = Access::get(v.backing);
  Node* dir = Access::get(directory);
  Lock volume(file->mount->commit_mutex);
  if (!volume) { return Status::Closed; }
  NodeLocks locks(file,dir);
  if (!locks) { return Status::Closed; }
  NodeStat now{};
  Status s = stat_locked(v.backing,now);
  if (s != Status::Ok) { return s; }
  // A writer may have opened or changed the new P2 name during commit.
  if (!Access::durable(stage) || now.change != Access::published_change(stage) ||
      now.size != v.size || now.links != 1 || file->changing || file->deleted) { return Status::Changed; }
  v.allocation=now.allocated_bytes;
  file->sealed=true;
#ifdef PAVONIS_SHELL_BRIDGE
  v.active=true;
  u64 ticket;
  s = dir->mount->changes.take(2,ticket);
  if (s != Status::Ok) { return s; }
  v.key = last ? last->key+1 : 2;
  if (last) { last->next = &v; } else { first = &v; }
  last = &v;
  dir->change = ticket;
  dir->directory_change = ticket+1;
#endif
  return Status::Ok;
}
Status install(const Approval& approval, Stage& stage, Version& v) {
  Status s = check_name(approval.application,v);
  if (s != Status::Ok) { return s; }
  s = retain(Access::data(stage),v.backing);
  if (s != Status::Ok) { return s; }
  NodeStat st{};
  s = stat(v.backing,st);
  if (s != Status::Ok) { return s; }
  if (st.identity.mount_id != data_id || st.links || st.kind != NodeKind::Regular ||
      !approval.bytes || st.size != approval.bytes) { return Status::Denied; }
  v.size = st.size;
  auto* page = static_cast<u8*>(kmalloc(xqtb::Page));
  if (!page) { return Status::NoMemory; }
  s = verify(approval,v,page);
  kfree(page);
  if (s == Status::Ok) { s = publish(stage); }
  if (s == Status::Ok) { s = commit(stage); }
  return s == Status::Ok ? activate(stage,v) : s;
}
#if PAVONIS_REMOTE
#include "catalog.inc"
#endif
}

bool ready() { return data_id!=0; }

Status initialize(const MountRef& data) {
  if (view.valid() || !data.valid() || Access::get(data)->executable) { return Status::Invalid; }
  PathRef covered;
  Status s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/installed",10},covered);
  if (s == Status::Ok) { s = register_backend(ops,nullptr,true,view,true); }
  if (s == Status::Ok) { s = root(view,directory); }
  if (s == Status::Ok) { s = attach_mount(view,covered); }
  release(covered);
  if (s == Status::Ok) {
    data_id = mount_identity(data);
#if PAVONIS_REMOTE
    s=restore();
    if (s!=Status::Ok) {
      data_id=0;
      while (first) {
        Version* v=first;
        first=v->next;
        release(v->backing);
        kfree(v);
      }
      last=nullptr;
      release(catalog);
    }
#endif
  }
  else if (view.valid()) { release(directory); unregister_backend(view); }
  return s;
}

#ifdef PAVONIS_SHELL_BRIDGE
Status publish_initial(const Approval& approval, Stage& stage) {
  Lock lock(installer);
  if (!lock) { return Status::Closed; }
  if (!data_id || Access::published(stage) ||
      Access::expectation(Access::observation(stage)) != Expectation::Absent) { return Status::Denied; }
  auto* v = static_cast<Version*>(kzalloc(sizeof(Version)));
  if (!v) { return Status::NoMemory; }
  Status s = install(approval,stage,*v);
  if (s != Status::Ok) { release(v->backing); kfree(v); }
  return s;
}
#endif
#if PAVONIS_REMOTE
Status change(const InstallManifest& op,Stage* staged) {
  Lock lock(installer);
  if (!lock) { return Status::Closed; }
  if (!data_id) { return Status::ReadOnly; }
  return transact(op,staged);
}
u32 index(const NodeRef& ref) {
  Node* n=Access::get(ref);
  return n && n->mount==Access::get(view) ? (u32)(n->key-1) : 0;
}
Status record(InstallRecord& out) {
  if (!ready()) { return Status::ReadOnly; }
  Version* v=find((u64)out.index+1);
  if (!v) { return Status::NotFound; }
  out.manifest=v->op;
  out.active=v->active;
  out.removed=v->retired;
  return Status::Ok;
}
#endif
}
#ifdef PAVONIS_SHELL_BRIDGE
#include "installed_probe.h"
#endif
#endif
