#include "range-support.h"
#include "synchronization.h"
#include "../../../src32/vfs/directory.h"
namespace {
void target(const char* s, ParentPath& out) { OK(resolve_parent(ResolveMode::KernelAbsolute, nullptr, {s,(u32)std::strlen(s)}, out)); }
void open(const char* s, NodeRef& out) { PathRef path; OK(resolve(ResolveMode::KernelAbsolute,nullptr,{s,(u32)std::strlen(s)},path)); OK(retain(path.node,out)); release(path); }
unsigned loads, active, maximum;
bool append_mode;
int fail_load;
Status sleeping_load(void* p, u64 key, BackendStat& out) {
  ++loads; host_sync::yield();
  if (fail_load && loads == 1) return Status::Io;
  return Script::load(p,key,out);
}
struct Load { MountRef* mount; NodeRef out; Status status; };
void load(void* p) { auto& r=*static_cast<Load*>(p); r.status=root(*r.mount,r.out); }
void cancel_first(void*) { host_sync::cancel(0); }
void loading(bool failure, bool cancellation) {
  Backend b; b.ops.load=sleeping_load; loads=0; fail_load=failure;
  Load a{&b.mount,{},Status::Invalid}, c{&b.mount,{},Status::Invalid};
  host_sync::spawn(load,&a); host_sync::spawn(load,&c);
  if (cancellation) host_sync::spawn(cancel_first,nullptr);
  host_sync::run();
  EXPECT(a.status, cancellation ? Status::Closed : failure ? Status::Io : Status::Ok); OK(c.status);
  assert(host_sync::blocked() && loads == (failure || cancellation ? 2u : 1u));
  if (!failure && !cancellation) assert(Access::get(a.out)==Access::get(c.out));
  release(a.out); release(c.out); assert(!Access::get(b.mount)->nodes && b.script.pins()==0);
  host_sync::reset();
}
PublishResult sleeping_publish(void* p,u64 dir,Name n,u64 key, [[maybe_unused]] BackendCallContext& call) { host_sync::yield(); return Script::publish(p,dir,n,key, call); }
CommitResult sleeping_commit(void* p) {
  ++active; if (active>maximum) maximum=active;
  host_sync::yield(); auto r=Script::commit(p); --active; return r;
}
struct StageCall { Stage* stage; Status status=Status::Invalid; bool commit=false; };
void stage_call(void* p) { auto& r=*static_cast<StageCall*>(p); r.status=r.commit ? commit(*r.stage) : publish(*r.stage); }
void publication() {
  Fixture f; Stage staged; ParentPath path; target("/new",path);
  OK(stage(path,Expectation::Absent,nullptr,0,staged)); release(path);
  IO(write_at(staged,0,"abc",3),Status::Ok,3);
  f.backend.ops.publish=sleeping_publish;
  StageCall a{&staged},b{&staged}; host_sync::spawn(stage_call,&a); host_sync::spawn(stage_call,&b); host_sync::run();
  OK(a.status); OK(b.status); assert(f.backend.script.publications==1 && host_sync::blocked()); host_sync::reset();
  active=maximum=0; f.backend.ops.commit=sleeping_commit; a.commit=b.commit=true;
  host_sync::spawn(stage_call,&a); host_sync::spawn(stage_call,&b); host_sync::run();
  OK(a.status); OK(b.status); assert(f.backend.script.commits==1 && maximum==1); host_sync::reset();
  NodeRef file; open("/new",file); IO(write_at(file,0,"x",1),Status::Ok,1);
  EXPECT(commit(staged),Status::Changed); StageInfo info{}; OK(stage_info(staged,info)); assert(info.durable && info.commit_sequence);
  // Two existing hard links and a replacement prepared before the seal.
  f.backend.script.alias(1,"alias",info.identity.object_key);
  NodeRef alias; open("/alias",alias); assert(Access::get(alias)==Access::get(file));
  ParentPath old; target("/alias",old); Stage pending; NodeStat st{}; OK(stat(alias,st));
  OK(stage(old,Expectation::Present,&alias,st.change,pending));
  Access::get(file)->sealed=true;
  IO(write_at(alias,0,"z",1),Status::ReadOnly,0);
  EXPECT(truncate(alias,0),Status::ReadOnly);
  EXPECT(publish(pending),Status::ReadOnly);
  EXPECT(remove(old,NodeKind::Regular),Status::ReadOnly);
  release(pending); release(old); release(alias);
  release(file); release(staged);
}
struct CommitCall { NodeRef* node; Status status=Status::Invalid; u64 sequence=0; };
void directory_commit(void* p) { auto& r=*static_cast<CommitCall*>(p); r.status=commit(*r.node,r.sequence); }
void volume_commit() {
  Fixture f; f.backend.script.add(1,"a",NodeKind::Directory); f.backend.script.add(1,"b",NodeKind::Directory);
  NodeRef a,b; open("/a",a); open("/b",b); active=maximum=0; f.backend.ops.commit=sleeping_commit;
  CommitCall x{&a},y{&b}; host_sync::spawn(directory_commit,&x); host_sync::spawn(directory_commit,&y); host_sync::run();
  OK(x.status); OK(y.status); assert(maximum==1 && x.sequence<y.sequence && f.backend.script.commits==2 && host_sync::blocked());
  host_sync::reset();
  // A failed commit releases the volume domain and never fabricates a sequence.
  f.backend.script.commit_error=Status::Io; x.sequence=y.sequence=0;
  host_sync::spawn(directory_commit,&x); host_sync::spawn(directory_commit,&y); host_sync::run();
  EXPECT(x.status,Status::Io); EXPECT(y.status,Status::Io); assert(!x.sequence && !y.sequence && maximum==1);
  host_sync::reset(); release(a); release(b);
}
MutationResult sleeping_rename(void* p,u64 a,Name x,u64 b,Name y, [[maybe_unused]] BackendCallContext& call) { host_sync::yield(); return Script::rename(p,a,x,b,y, call); }
struct Rename { ParentPath* source; ParentPath* destination; Status status=Status::Invalid; };
void rename_call(void* p) { auto& r=*static_cast<Rename*>(p); r.status=rename(*r.source,*r.destination); }
struct Resolve { Status status=Status::Invalid; PathRef path; };
void resolve_call(void* p) { auto& r=*static_cast<Resolve*>(p); r.status=resolve(ResolveMode::KernelAbsolute,nullptr,{"/b/moved",8},r.path); }
void topology_test() {
  Fixture f; f.backend.script.add(1,"a",NodeKind::Directory); f.backend.script.add(1,"b",NodeKind::Directory);
  ParentPath a,b; target("/a",a); target("/b/moved",b); f.backend.ops.rename=sleeping_rename;
  Rename x{&a,&b},y{&a,&b}; Resolve z;
  host_sync::spawn(rename_call,&x); host_sync::spawn(rename_call,&y); host_sync::spawn(resolve_call,&z); host_sync::run();
  OK(x.status); EXPECT(y.status,Status::NotFound); OK(z.status);
  assert(f.backend.script.renames==1 && host_sync::blocked());
  release(z.path); release(a); release(b); host_sync::reset();
  // Ancestor validation remains in the same topology transaction.
  ParentPath source,destination; target("/b",source); target("/b/moved/loop",destination);
  Status status=rename(source,destination); assert(status==Status::Invalid || status==Status::Busy);
  assert(f.backend.script.renames==1); release(source); release(destination);
}
WriteResult sleeping_write(void* p,u64 key,u64 offset,const void* data,u32 bytes,WriteIntent intent, [[maybe_unused]] BackendCallContext& call) { host_sync::yield(); return Script::write(p,key,offset,data,bytes,intent, call); }
struct Write { NodeRef* node; IoResult result{Status::Invalid,0}; };
void write_call(void* p) { auto& r=*static_cast<Write*>(p); r.result=append_mode ? append(*r.node,"123",3) : write_at(*r.node,0,"123",3); }
void cancel_second(void*) { host_sync::cancel(1); }
void cancellation() {
  append_mode=false;
  Fixture f; f.backend.script.add(1,"file"); NodeRef file; open("/file",file);
  f.backend.ops.write_at=sleeping_write; f.backend.script.short_write=1; f.backend.script.write_error=Status::Io;
  Write a{&file},b{&file}; host_sync::spawn(write_call,&a); host_sync::spawn(write_call,&b); host_sync::spawn(cancel_second,nullptr); host_sync::run();
  IO(a.result,Status::Io,1); IO(b.result,Status::Closed,0); assert(f.backend.script.writes==1 && host_sync::blocked()); host_sync::reset();
  f.backend.ops.write_at=Script::write; f.backend.script.short_write=~0u; f.backend.script.write_error=Status::Ok;
  IO(append(file,"z",1),Status::Ok,1); NodeStat info{}; OK(stat(file,info)); assert(info.size==2);
  // EOF sampling and write share one node lock across a sleeping backend.
  append_mode=true; f.backend.ops.write_at=sleeping_write;
  host_sync::spawn(write_call,&a); host_sync::spawn(write_call,&b); host_sync::run();
  IO(a.result,Status::Ok,3); IO(b.result,Status::Ok,3); assert(host_sync::blocked()); host_sync::reset();
  OK(stat(file,info)); assert(info.size==8); release(file);
  // Cancellation of a loading owner releases its pin and wakes the follower.
  loading(false,true);
}
bool read_done, save_done;
CommitResult gated_commit(void* p) {
  while (!read_done) host_sync::yield();
  save_done = true; return Script::commit(p);
}
struct ReadCall { const char* path; NodeRef* file; };
void independent_read(void* p) {
  auto& r=*static_cast<ReadCall*>(p); NodeRef opened; open(r.path,opened);
  char data[3]; IO(read_at(*r.file,0,data,3),Status::Ok,3);
  assert(!save_done); release(opened); read_done=true;
}
void independent_reads() {
  Fixture f; const auto home=f.backend.script.add(1,"home",NodeKind::Directory);
  f.backend.script.add(home,"file",NodeKind::Regular,"abc");
  NodeRef directory,file; open("/home",directory); open("/home/file",file);
  read_done=save_done=false; f.backend.ops.commit=gated_commit;
  CommitCall c{&directory}; ReadCall r{"/home/file",&file}; Write w{&file}; append_mode=false;
  host_sync::spawn(directory_commit,&c); host_sync::spawn(write_call,&w); host_sync::spawn(independent_read,&r);
  host_sync::run(); OK(c.status); IO(w.result,Status::Ok,3); assert(read_done&&save_done);
  host_sync::reset(); release(file); release(directory);
}
u64 slow_directory;
Status gated_lookup(void* p,u64 parent,Name name,u64& key) {
  if (parent==slow_directory) while (!read_done) host_sync::yield();
  return Script::lookup(p,parent,name,key);
}
struct PathCall { const char* name; bool fast; };
void parallel_lookup(void* p) {
  auto& r=*static_cast<PathCall*>(p); NodeRef node; open(r.name,node); release(node);
  if (r.fast) read_done=true;
}
void parallel_paths() {
  Fixture f; slow_directory=f.backend.script.add(1,"a",NodeKind::Directory);
  auto b=f.backend.script.add(1,"b",NodeKind::Directory);
  f.backend.script.add(slow_directory,"file"); f.backend.script.add(b,"file");
  f.backend.ops.lookup=gated_lookup; read_done=false;
  PathCall a{"/a/file",false},c{"/b/file",true};
  host_sync::spawn(parallel_lookup,&a); host_sync::spawn(parallel_lookup,&c);
  host_sync::run(); assert(read_done); host_sync::reset();
}
struct CreateCall { ParentPath* path; bool exclusive; Status status=Status::Invalid; NodeRef node; };
void create_call(void* p) {
  auto& r=*static_cast<CreateCall*>(p); NodeRef missing;
  EXPECT(lookup(r.path->parent.node,r.path->name(),missing),Status::NotFound);
  NodeReservation reserve; OK(reserve_node(r.path->parent.node,NodeKind::Regular,reserve));
  host_sync::yield();
  r.status=create(*r.path,NodeKind::Regular,reserve,r.node,r.exclusive); release(reserve);
}
void open_create() {
  for (bool exclusive : {false,true}) {
    Fixture f; ParentPath path; target("/created",path);
    CreateCall a{&path,exclusive},b{&path,exclusive};
    host_sync::spawn(create_call,&a); host_sync::spawn(create_call,&b); host_sync::run();
    OK(a.status); EXPECT(b.status,exclusive?Status::Exists:Status::Ok);
    if (!exclusive) assert(Access::get(a.node)==Access::get(b.node));
    assert(f.backend.script.creates==1); host_sync::reset(); release(a.node); release(b.node); release(path);
  }
}
void conditional_changes() {
  Fixture f;
  auto dir=f.backend.script.add(1,"tree",NodeKind::Directory);
  f.backend.script.add(dir,"keep",NodeKind::Regular);
  NodeRef file;
  open("/tree/keep",file);
  ParentPath from,to,child,keep;
  target("/tree",from); target("/moved",to);
  target("/tree/new",child); target("/tree/keep",keep);
  Stage staged;
  OK(stage(child,Expectation::Absent,nullptr,0,staged));
  ReclaimSink sink(Access::get(f.backend.mount)->background_reclaim);
  MutationStamp stamp{};
  BackendCallContext guarded{sink,nullptr,&stamp};
  OK(mutation_stamp(file,stamp));
  IO(write_at(file,0,"a",1),Status::Ok,1);
  EXPECT(publish(staged,&guarded),Status::Changed);
  OK(mutation_stamp(file,stamp));
  OK(rename(from,to));
  NodeReservation reservation;
  NodeRef output;
  OK(reserve_node(child.parent.node,NodeKind::Directory,reservation));
  EXPECT(create(child,NodeKind::Directory,reservation,output,true,nullptr,&guarded),Status::Changed);
  release(reservation);
  EXPECT(remove(keep,NodeKind::Regular,&guarded),Status::Changed);
  EXPECT(publish(staged,&guarded),Status::Changed);
  assert(!f.backend.script.publications && !output.valid());
  release(staged);
  OK(mutation_stamp(file,stamp));
  OK(remove(keep,NodeKind::Regular,&guarded));
  MutationStamp next{};
  OK(mutation_stamp(file,next));
  assert(next.sequence==stamp.sequence+1);
  EXPECT(remove(to,NodeKind::Directory,&guarded),Status::Changed);
  release(file); release(from); release(to); release(child); release(keep);
}
void deleted_directory() {
  conditional_changes();
  Fixture f; f.backend.script.add(1,"opened",NodeKind::Directory);
  NodeRef opened; open("/opened",opened); ParentPath from,to;
  target("/opened",from); target("/moved",to); OK(rename(from,to)); release(from);
  OK(remove(to,NodeKind::Directory)); NodeRef child;
  EXPECT(lookup(opened,{"child",5},child),Status::NotFound);
  EXPECT(operation_status(opened,Operation::Iterate),Status::NotFound);
  EXPECT(operation_status(opened,Operation::Create),Status::NotFound);
  PathRef dead; OK(retain(to.parent.mount,dead.mount)); OK(retain(opened,dead.node));
  PathRef out; EXPECT(resolve(ResolveMode::Beneath,&dead,{".",1},out),Status::NotFound);
  release(dead); release(opened); release(to);
}

struct AncestryRead { PathRef* anchor; Status status=Status::Invalid; PathRef out; };
void ancestry_move(void* p) { rename_call(p); read_done=true; }
void ancestry_revalidate() {
  Fixture f; auto work=f.backend.script.add(1,"work",NodeKind::Directory);
  auto a=f.backend.script.add(work,"a",NodeKind::Directory);
  slow_directory=f.backend.script.add(a,"sub",NodeKind::Directory);
  f.backend.script.add(slow_directory,"file"); f.backend.script.add(work,"secret");
  PathRef anchor; OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/work",5},anchor));
  ParentPath from,to; target("/work/a",from); target("/moved",to);
  // Pause on lookup inside sub while an ancestor moves out of the authority.
  f.backend.ops.lookup=gated_lookup; read_done=false;
  AncestryRead reader{&anchor}; Rename mover{&from,&to};
  // Include a real lookup before '..' to force the scheduling boundary.
  host_sync::spawn([](void* p) {
    auto& r=*static_cast<AncestryRead*>(p);
    r.status=resolve(ResolveMode::Beneath,r.anchor,{"a/sub/file",10},r.out);
  },&reader);
  host_sync::spawn(ancestry_move,&mover); host_sync::run();
  OK(mover.status); EXPECT(reader.status,Status::NotFound); assert(!reader.out.node.valid()&&!reader.out.mount.valid());
  host_sync::reset(); release(from); release(to); release(anchor);
  target("/moved",from); target("/again",to);
  NodeRef moved; open("/moved",moved); auto* node=Access::get(moved);
  const u64 previous=node->ancestry_version; node->ancestry_version=~0ull;
  EXPECT(rename(from,to),Status::Limit); assert(node->ancestry_version==~0ull && !registry.namespace_writers);
  node->ancestry_version=previous; release(moved); release(from); release(to);
}
MutationResult delayed_directory_move(void* p,u64 a,Name x,u64 b,Name y, [[maybe_unused]] BackendCallContext& call) {
  while(!read_done) host_sync::yield();
  return Script::rename(p,a,x,b,y, call);
}
void unrelated_path_during_move(void*) {
  PathRef out; OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/right/file",11},out));
  release(out); read_done=true;
}
void unrelated_moves() {
  Fixture f; auto left=f.backend.script.add(1,"left",NodeKind::Directory);
  auto right=f.backend.script.add(1,"right",NodeKind::Directory);
  f.backend.script.add(left,"old",NodeKind::Directory); f.backend.script.add(right,"file");
  ParentPath old,next; target("/left/old",old); target("/left/new",next);
  f.backend.ops.rename=delayed_directory_move;
  for(u32 i=0;i<40;++i) {
    read_done=false; Rename mover{i&1?&next:&old,i&1?&old:&next};
    host_sync::spawn(rename_call,&mover); host_sync::spawn(unrelated_path_during_move,nullptr);
    host_sync::run(); OK(mover.status); assert(read_done); host_sync::reset();
  }
  release(old); release(next);
}
Status sleeping_root(void* p,u64& out) { host_sync::yield(); return Script::root(p,out); }
struct Registration { BackendOps* ops; Script* script; MountRef out; Status status=Status::Invalid; };
void registration_call(void* p) { auto& r=*static_cast<Registration*>(p); r.status=register_backend(*r.ops,r.script,false,r.out); }
struct Attachment { MountRef* mount; const PathRef* covered; Status status=Status::Invalid; };
void attachment_call(void* p) { auto& r=*static_cast<Attachment*>(p); r.status=r.covered?attach_mount(*r.mount,*r.covered):attach_root(*r.mount); }
void mount_interleavings() {
  // Callback sleeps must not publish two backends into one free registry slot.
  {
    Script a,b; auto ops=operations(); ops.root=sleeping_root;
    Registration x{&ops,&a},y{&ops,&b}; host_sync::spawn(registration_call,&x); host_sync::spawn(registration_call,&y);
    host_sync::run(); OK(x.status); OK(y.status); assert(host_sync::blocked());
    assert(Access::get(x.out)->slot!=Access::get(y.out)->slot && mount_identity(x.out)!=mount_identity(y.out));
    host_sync::reset(); OK(unregister_backend(x.out)); OK(unregister_backend(y.out));
  }
  {
    Backend a,b; a.ops.load=b.ops.load=sleeping_load; loads=0; fail_load=0;
    Attachment x{&a.mount,nullptr},y{&b.mount,nullptr};
    host_sync::spawn(attachment_call,&x); host_sync::spawn(attachment_call,&y); host_sync::run();
    OK(x.status); EXPECT(y.status,Status::Busy); assert(registry.namespace_root==Access::get(a.mount)); host_sync::reset();
  }
  {
    Fixture f; f.backend.script.add(1,"cover",NodeKind::Directory);
    PathRef covered; OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/cover",6},covered));
    ParentPath old,next; target("/cover",old); target("/moved",next);
    Backend a,b; a.ops.load=b.ops.load=sleeping_load; loads=0; fail_load=0;
    Attachment x{&a.mount,&covered},y{&b.mount,&covered}; Rename mover{&old,&next};
    host_sync::spawn(attachment_call,&x); host_sync::spawn(attachment_call,&y); host_sync::spawn(rename_call,&mover);
    host_sync::run(); OK(x.status); EXPECT(y.status,Status::Busy); EXPECT(mover.status,Status::Busy); host_sync::reset();
    release(old); release(next); release(covered);
  }
}
unsigned mutators, readers;
u64 writing_key;
std::map<u64,unsigned> read_keys;
std::vector<u64> write_keys;
struct MutationGuard {
  MutationGuard(u64 key=0, u64 second=0, u64 third=0) {
    assert(!mutators++); writing_key=key;
    for (auto k : {key,second,third}) if (k) { assert(!read_keys[k]); write_keys.push_back(k); }
    host_sync::yield();
  }
  ~MutationGuard() { assert(mutators==1); --mutators; writing_key=0; write_keys.clear(); }
};
struct ReadGuard {
  u64 key;
  explicit ReadGuard(u64 k) : key(k) {
    for(auto w:write_keys) assert(w!=key);
    ++read_keys[key]; ++readers; host_sync::yield();
    for(auto w:write_keys) assert(w!=key);
  }
  ~ReadGuard() { --read_keys[key]; --readers; }
};
WriteResult guarded_write(void* p,u64 k,u64 o,const void* b,u32 n,WriteIntent intent, [[maybe_unused]] BackendCallContext& call) { MutationGuard guard(k); return Script::write(p,k,o,b,n,intent, call); }
MutationResult guarded_rename(void* p,u64 a,Name x,u64 b,Name y, [[maybe_unused]] BackendCallContext& call) {
  auto* e=static_cast<Script*>(p)->entry(a,x); MutationGuard guard(a,b,e?e->key:0); return Script::rename(p,a,x,b,y, call);
}
PublishResult guarded_publish(void* p,u64 a,Name n,u64 k, [[maybe_unused]] BackendCallContext& call) { MutationGuard guard(a,k); return Script::publish(p,a,n,k, call); }
MutationResult guarded_truncate(void* p,u64 k,u64 n, [[maybe_unused]] BackendCallContext& call) { MutationGuard guard(k); return Script::truncate(p,k,n, call); }
MutationResult guarded_create(void* p,u64 a,Name n,NodeKind k,CreatedNode& out, [[maybe_unused]] BackendCallContext& call) { MutationGuard guard(a); return Script::create(p,a,n,k,out, call); }
MutationResult guarded_remove(void* p,u64 a,Name n,NodeKind k, [[maybe_unused]] BackendCallContext& call) {
  auto* e=static_cast<Script*>(p)->entry(a,n); MutationGuard guard(a,e?e->key:0); return Script::remove(p,a,n,k, call);
}
CommitResult guarded_commit(void* p) { MutationGuard guard; return Script::commit(p); }
IoResult guarded_read(void* p,u64 k,u64 o,void* b,u32 n) { ReadGuard guard(k); return Script::read(p,k,o,b,n); }
Status guarded_stat(void* p,u64 k,BackendStat& out) { ReadGuard guard(k); return Script::stat(p,k,out); }
Status guarded_lookup(void* p,u64 k,Name n,u64& out) { ReadGuard guard(k); return Script::lookup(p,k,n,out); }
Status guarded_iterate(void* p,u64 key,u64 cookie,DirectorySink& sink) {
  ReadGuard guard(key); auto& script=*static_cast<Script*>(p); ++script.iterations;
  for(u64 i=cookie;i<script.entries.size();++i) {
    if(!sink.scan(64)) return Status::Ok;
    const auto& e=script.entries[(u32)i];
    if(e.used && e.parent==key) {
      if(!sink.emit(e.key,i+1,script.inode(e.key).attrs.kind,{e.name.data(),(u32)e.name.size()})) return Status::Ok;
    } else if(!sink.skip(i+1)) return Status::Ok;
  }
  sink.end(); return Status::Ok;
}
void guarded_backend(Backend& b) {
  b.ops.write_at=guarded_write; b.ops.read_at=guarded_read; b.ops.stat=guarded_stat;
  b.ops.rename=guarded_rename; b.ops.commit=guarded_commit; b.ops.create=guarded_create;
  b.ops.remove=guarded_remove; b.ops.truncate=guarded_truncate; b.ops.lookup=guarded_lookup;
  b.ops.publish=guarded_publish; b.ops.iterate=guarded_iterate;
}
u32 random_next(u32& state) { state^=state<<13; state^=state>>17; state^=state<<5; return state; }
struct Mixed { NodeRef* file; NodeRef* directory; ParentPath* a; ParentPath* b; ParentPath* scratch; u32 seed; };
void mixed_actor(void* p) {
  auto& r=*static_cast<Mixed*>(p);
  for (u32 i=0;i<625;++i) {
    const auto op=random_next(r.seed)%11;
    if (op==0) { IO(append(*r.file,"x",1),Status::Ok,1); }
    else if (op==1) { char c; auto result=read_at(*r.file,0,&c,1); OK(result.status); assert(result.bytes<=1); }
    else if (op==2) { u64 seq=0; OK(commit(*r.directory,seq)); assert(seq); }
    else if (op==3) {
      auto status=rename(*r.a,*r.b); assert(status==Status::Ok || status==Status::NotFound || status==Status::Exists);
    } else if(op==4) {
      auto status=rename(*r.b,*r.a); assert(status==Status::Ok || status==Status::NotFound || status==Status::Exists);
    } else if(op==5) { OK(truncate(*r.file,random_next(r.seed)%16)); }
    else if(op==6) { IO(write_at(*r.file,random_next(r.seed)%16,"w",1),Status::Ok,1); }
    else if(op==7) { NodeStat info{}; OK(stat(*r.file,info)); }
    else if(op==8) {
      NodeReservation reservation; NodeRef node;
      OK(reserve_node(r.scratch->parent.node,NodeKind::Regular,reservation));
      OK(create(*r.scratch,NodeKind::Regular,reservation,node,false)); release(reservation); release(node);
    } else if(op==9) {
      auto status=remove(*r.scratch,NodeKind::Regular); assert(status==Status::Ok || status==Status::NotFound);
    } else { u8 data[512]; DirectoryProgress progress{}; OK(read_directory(*r.directory,0,data,sizeof(data),progress)); }

  }
}
void mixed_seeded() {
  Fixture f; f.backend.script.add(1,"file",NodeKind::Regular,"x");
  NodeRef file,rootnode; open("/file",file); open("/",rootnode); ParentPath a,b,scratch; target("/file",a); target("/other",b); target("/scratch",scratch);
  guarded_backend(f.backend);
  Mixed actors[4]; for (u32 i=0;i<4;++i) { actors[i]={&file,&rootnode,&a,&b,&scratch,0x9131401u+i}; host_sync::spawn(mixed_actor,&actors[i]); }
  host_sync::run(); host_sync::reset(); assert(!mutators&&!readers&&!writing_key);
  release(a); release(b); release(scratch); release(file); release(rootnode);
}
struct SharedStage { Stage* stage; u32 seed; };
void stage_actor(void* p) {
  auto& r=*static_cast<SharedStage*>(p);
  for (u32 i=0;i<100;++i) {
    auto op=random_next(r.seed)%6;
    if (op==0) { auto result=append(*r.stage,"x",1); assert(result.status==Status::Ok || result.status==Status::Busy); }
    else if (op==1) { OK(publish(*r.stage)); }
    else if (op==2) { auto status=commit(*r.stage); assert(status==Status::Ok || status==Status::Again); }
    else if(op==3) { char c; auto result=read_at(*r.stage,0,&c,1); assert(result.status==Status::Ok || result.status==Status::Busy); }
    else if(op==4) { StageInfo info{}; OK(stage_info(*r.stage,info)); assert(!info.durable || (info.published && info.commit_sequence)); }
    else { auto result=write_at(*r.stage,0,"w",1); assert(result.status==Status::Ok || result.status==Status::Busy); }
  }
}
struct PrivateStages { ParentPath* path; u32 seed; };
void private_stage_actor(void* p) {
  auto& r=*static_cast<PrivateStages*>(p);
  for(u32 i=0;i<100;++i) {
    NodeRef target_node; auto found=lookup(r.path->parent.node,r.path->name(),target_node);
    assert(found==Status::Ok || found==Status::NotFound);
    NodeStat info{}; if(found==Status::Ok) OK(stat(target_node,info));
    Stage candidate;
    auto made=stage(*r.path,found==Status::Ok?Expectation::Present:Expectation::Absent,
      found==Status::Ok?&target_node:nullptr,info.change,candidate);
    release(target_node);
    if(made==Status::Changed || made==Status::NotFound || made==Status::Exists) continue;
    OK(made); IO(write_at(candidate,0,"candidate",9),Status::Ok,9);
    host_sync::yield();
    const auto published=publish(candidate); assert(published==Status::Ok || published==Status::Changed);
    if(published==Status::Ok) {
      const auto committed=commit(candidate); assert(committed==Status::Ok || committed==Status::Changed);
      StageInfo state{}; OK(stage_info(candidate,state)); assert(state.published && (!state.durable || state.commit_sequence));
    }
    release(candidate);
    if(random_next(r.seed)&1) host_sync::yield();
  }
}
void private_stages() {
  Fixture f; ParentPath path; target("/replace",path); guarded_backend(f.backend);
  PrivateStages actors[4];
  for(u32 i=0;i<4;++i) { actors[i]={&path,0x9151401u+i}; host_sync::spawn(private_stage_actor,&actors[i]); }
  host_sync::run(); host_sync::reset(); assert(f.backend.script.publications>0 && !mutators&&!readers);
  release(path);
}
void stage_seeded() {
  Fixture f; ParentPath path; target("/new",path); Stage save;
  OK(stage(path,Expectation::Absent,nullptr,0,save)); release(path);
  f.backend.ops.write_at=guarded_write; f.backend.ops.read_at=guarded_read;
  f.backend.ops.publish=guarded_publish; f.backend.ops.commit=guarded_commit;
  SharedStage actors[4]; for (u32 i=0;i<4;++i) { actors[i]={&save,0x9141401u+i}; host_sync::spawn(stage_actor,&actors[i]); }
  host_sync::run(); host_sync::reset(); OK(publish(save)); OK(commit(save));
  assert(f.backend.script.publications==1 && f.backend.script.commits==1 && !mutators&&!readers);
  release(save);
}

}
int main() {
  loading(false,false); assert(!allocations); std::puts("PASS vfs.concurrency.load-unique");
  loading(true,false); assert(!allocations); std::puts("PASS vfs.concurrency.load-recovery");
  publication(); assert(!allocations); std::puts("PASS vfs.concurrency.publication");
  volume_commit(); assert(!allocations); std::puts("PASS vfs.concurrency.volume-commit");
  topology_test(); ancestry_revalidate(); unrelated_moves(); mount_interleavings(); assert(!allocations); std::puts("PASS vfs.concurrency.topology");
  cancellation(); assert(!allocations); std::puts("PASS vfs.concurrency.cancellation");
  independent_reads(); assert(!allocations); std::puts("PASS vfs.concurrency.independent-read");
  parallel_paths(); assert(!allocations); std::puts("PASS vfs.concurrency.parallel-path");
  open_create(); assert(!allocations); std::puts("PASS vfs.concurrency.open-create");
  deleted_directory(); assert(!allocations); std::puts("PASS vfs.concurrency.deleted-directory");
  mixed_seeded(); assert(!allocations); std::puts("PASS vfs.concurrency.mixed-seeded");
  stage_seeded(); private_stages(); assert(!allocations); std::puts("PASS vfs.concurrency.stage-seeded");
}
