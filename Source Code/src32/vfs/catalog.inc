// Included by installed.cpp in the HP remote variant. A snapshot contains
// a fixed header, ordered little-endian records and an HMAC-SHA256 trailer.
// Only trusted transitions are serialized. Never sign bytes supplied by P2.
NodeRef catalog;
constexpr char statePath[]="/home/.pavonis-state";
constexpr u32 header[]={0x31435056,1,sizeof(InstallManifest),0};
struct Work {
  ParentPath path;
  Stage staged;
  Sha256 hash;
  u8 page[xqtb::Page];
};
bool same(const void* a,const void* b,u32 n) {
  u32 diff=0;
  for (u32 i=0;i<n;++i) { diff|=((const u8*)a)[i]^((const u8*)b)[i]; }
  return !diff;
}
void pad(Sha256& h,u8 value) {
  constexpr u8 secret[]=PAVONIS_CATALOG_KEY;
  static_assert(sizeof(secret)==32);
  u8 block[64];
  for (u32 i=0;i<64;++i) { block[i]=value^(i<sizeof(secret)?secret[i]:0); }
  h=Sha256{};
  h.add(block,sizeof(block));
}
void tag(Sha256& h,u8* out) {
  h.finish(out);
  pad(h,0x5c);
  h.add(out,32);
  h.finish(out);
}
Status exact(const NodeRef& n,u64 pos,void* dst,u32 bytes) {
  auto io=read_at(n,pos,dst,bytes);
  if (io.status!=Status::Ok) { return io.status; }
  return io.bytes==bytes?Status::Ok:Status::Io;
}
bool payload(const Version& v) {
  return v.op.action==InstallAction::Activate || v.op.action==InstallAction::Candidate;
}
void filename(const Version& v,char* name) {
  constexpr char digits[]="0123456789abcdef";
  memcpy(name,".pavonis-",9);
  for (u32 i=0;i<16;++i) {
    name[9+2*i]=digits[v.op.operation[i]>>4];
    name[10+2*i]=digits[v.op.operation[i]&15];
  }
  name[41]=0;
}
Status validate(Version& v,Version*& selected) {
  const auto& m=v.op;
  if (m.version!=2 || m.arch!=3 || m.note!=xqtb::CurrentAbi || (m.required&~15u) ||
      m.expected==~0u || m.name[26] || m.name[27] || (last && last->key>=0x100000000ull)) {
    return Status::Invalid;
  }
  Status s=check_name({m.name,strlen(m.name)},v);
  if (s!=Status::Ok) { return s; }
  u32 generation=0;
  for (Version* p=first;p;p=p->next) {
    if (same(p->op.operation,m.operation,16)) { return Status::Exists; }
    if (!streq(p->name,v.name)) { continue; }
    generation=p->op.expected+1;
    if (payload(*p) && !p->retired && generation==m.target) { selected=p; }
  }
  if (generation!=m.expected) { return Status::Changed; }
  v.key=last?last->key+1:2;
  if (payload(v)) {
    if (m.target || !m.bytes) { return Status::Invalid; }
    if (m.action==InstallAction::Activate) { selected=&v; }
    v.size=m.bytes;
    return Status::Ok;
  }
  if (m.action==InstallAction::Uninstall) {
    if (m.target || !generation) { return Status::Invalid; }
    return Status::Ok;
  }
  if (m.action!=InstallAction::Select || !selected || !same(selected->op.digest,m.digest,32) ||
      !same(selected->op.build,m.build,32)) { return Status::NotFound; }
  return Status::Ok;
}
// No waits in this critical section. Directory cookies remain valid even
// after removal because event ordinals never change or get reused.
void apply(Version& v,Version* selected) {
  if (v.op.action!=InstallAction::Candidate) {
    for (Version* p=first;p;p=p->next) {
      if (!streq(p->name,v.name)) { continue; }
      p->active=false;
      if (v.op.action==InstallAction::Uninstall) { p->retired=true; }
    }
    if (selected) { selected->active=true; }
  }
  if (last) { last->next=&v; } else { first=&v; }
  last=&v;
}
Status check_bytes(Version& v,u8* page) {
  Approval a{{v.op.name,strlen(v.op.name)},v.size,{}};
  memcpy(a.sha256,v.op.digest,32);
  return verify(a,v,page);
}
Status recover_file(Version& v,Work& work) {
  char name[42];
  filename(v,name);
  Status s=lookup(work.path.parent.node,{name,41},v.backing);
  if (s!=Status::Ok) { return s; }
  NodeStat st{};
  s=stat(v.backing,st);
  if (s!=Status::Ok) { return s; }
  if (st.identity.mount_id!=data_id || st.size!=v.size || st.links!=1 ||
      st.kind!=NodeKind::Regular || st.readonly) { return Status::Corrupt; }
  s=check_bytes(v,work.page);
  if (s==Status::Ok) {
    Access::get(v.backing)->sealed=true;
    v.allocation=st.allocated_bytes;
  }
  return s;
}
Status load_catalog(Work& w) {
  Status s=lookup(w.path.parent.node,w.path.name(),catalog);
  if (s==Status::NotFound) { return Status::Ok; }
  if (s!=Status::Ok) { return s; }
  NodeStat st{};
  s=stat(catalog,st);
  if (s!=Status::Ok) { return s; }
  if (st.identity.mount_id!=data_id || st.kind!=NodeKind::Regular || st.links!=1 ||
      st.size<sizeof(header)+sizeof(InstallManifest)+32 ||
      (st.size-sizeof(header)-32)%sizeof(InstallManifest)) { return Status::Corrupt; }
  Access::get(catalog)->sealed=true; // Boot only, before any untrusted handle.
  pad(w.hash,0x36);
  const u64 end=st.size-32;
  for (u64 offset=0;offset<end;) {
    u32 n=end-offset>sizeof(w.page)?sizeof(w.page):(u32)(end-offset);
    s=exact(catalog,offset,w.page,n);
    if (s!=Status::Ok) { return s; }
    if (!offset && !same(w.page,header,sizeof(header))) { return Status::Corrupt; }
    w.hash.add(w.page,n);
    offset+=n;
  }
  u8 signature[32];
  tag(w.hash,signature);
  s=exact(catalog,end,w.page,32);
  if (s!=Status::Ok || !same(signature,w.page,32)) { return Status::Corrupt; }
  // Replay metadata first. Uninstalled bytes need no longer exist.
  for (u64 offset=sizeof(header);offset<end;offset+=sizeof(InstallManifest)) {
    auto* v=(Version*)kzalloc(sizeof(Version));
    if (!v) { return Status::NoMemory; }
    Version* selected=nullptr;
    s=exact(catalog,offset,&v->op,sizeof(v->op));
    if (s==Status::Ok) { s=validate(*v,selected); }
    if (s!=Status::Ok) { kfree(v); return s; }
    apply(*v,selected);
  }
  for (Version* v=first;v;v=v->next) {
    if (payload(*v) && !v->retired) {
      s=recover_file(*v,w);
      if (s!=Status::Ok) { return s; }
    }
  }
  return Status::Ok;
}
Status begin(Work& w) {
  Status s=resolve_parent(ResolveMode::KernelAbsolute,nullptr,{statePath,sizeof(statePath)-1},w.path);
  if (s!=Status::Ok) { return s; }
  return mount_identity(w.path.parent.mount)==data_id?Status::Ok:Status::CrossDevice;
}
void finish(Work* w) {
  release(w->staged);
  release(w->path.parent);
  kfree(w);
}
Status restore() {
  Work* w=(Work*)kzalloc(sizeof(Work));
  if (!w) { return Status::NoMemory; }
  Status s=begin(*w);
  if (s==Status::Ok) { s=load_catalog(*w); }
  finish(w);
  return s;
}
Status emit(Work& w,u64& pos,const void* data,u32 n) {
  auto io=write_at(w.staged,pos,data,n);
  if (io.status!=Status::Ok) { return io.status; }
  if (io.bytes!=n) { return Status::Io; }
  w.hash.add(data,n);
  pos+=n;
  return Status::Ok;
}
__attribute__((noinline)) Status save(Version& add,Work& w) {
  NodeStat old{};
  Status s=catalog.valid()?stat(catalog,old):Status::Ok;
  if (s!=Status::Ok) { return s; }
  s=stage(w.path,catalog.valid()?Expectation::Present:Expectation::Absent,
          catalog.valid()?&catalog:nullptr,old.change,w.staged);
  if (s!=Status::Ok) { return s; }
  pad(w.hash,0x36);
  u64 pos=0;
  s=emit(w,pos,header,sizeof(header));
  for (Version* v=first;s==Status::Ok && v;v=v->next) {
    s=emit(w,pos,&v->op,sizeof(v->op));
  }
  if (s==Status::Ok) { s=emit(w,pos,&add.op,sizeof(add.op)); }
  if (s!=Status::Ok) { return s; }
  u8 signature[32];
  tag(w.hash,signature);
  s=emit(w,pos,signature,32);
  if (s!=Status::Ok) { return s; }
  ReclaimSink sink(Access::get(w.path.parent.mount)->background_reclaim);
  BackendCallContext call{sink,nullptr,nullptr,catalog.valid()?&catalog:nullptr,true};
  s=publish(w.staged,&call);
  if (s==Status::Ok) {
    release(catalog);
    s=retain(Access::data(w.staged),catalog);
    if (s==Status::Ok) { s=commit(w.staged); }
  }
  if (s!=Status::Ok && Access::published(w.staged)) {
    data_id=0; // Uncertain binding. No further transactions before recovery.
    return Status::Io;
  }
  return s;
}
void discard(Version& v,Work& w) {
  if (!v.backing.valid() || v.unlinked) { return; }
  filename(v,w.path.final_name);
  w.path.name_length=41;
  ReclaimSink sink(Access::get(w.path.parent.mount)->background_reclaim);
  BackendCallContext call{sink,nullptr,nullptr,&v.backing};
  // Compare the exact sealed inode under the volume lock. An unlinked inode
  // remains pinned for readers and processes until the view's final forget.
  if (remove(w.path,NodeKind::Regular,&call)!=Status::Ok) { return; }
  v.unlinked=true;
  if (!v.pinned) { release(v.backing); }
}
Status entry(Version& v,Stage* staged,Work& w) {
  Version* selected=nullptr;
  Status s=validate(v,selected);
  if (s!=Status::Ok) { return s; }
  if (payload(v)) {
    if (!staged || Access::published(*staged)) { return Status::Denied; }
    auto& obs=Access::observation(*staged);
    char name[42];
    filename(v,name);
    if (Access::expectation(obs)!=Expectation::Absent ||
        Access::get(Access::parent(obs))!=Access::get(w.path.parent.node) ||
        Access::name(obs).length!=41 || !same(Access::name(obs).bytes,name,41)) { return Status::Denied; }
    Approval a{{v.op.name,strlen(v.op.name)},v.size,{}};
    memcpy(a.sha256,v.op.digest,32);
    s=install(a,*staged,v);
  } else if (selected) {
    s=check_bytes(*selected,w.page);
  }
  if (s!=Status::Ok) { return s; }
  Node* dir=Access::get(directory);
  u64 ticket=0;
  s=dir->mount->changes.take(2,ticket);
  if (s==Status::Ok) { s=save(v,w); }
  if (s!=Status::Ok) {
    if (data_id && v.backing.valid()) { discard(v,w); }
    return s;
  }
  {
    NodeLocks locks(dir);
    if (!locks) { data_id=0; return Status::Io; }
    apply(v,selected);
    dir->change=ticket;
    dir->directory_change=ticket+1;
  }
  if (v.op.action==InstallAction::Uninstall) {
    for (Version* p=first;p;p=p->next) {
      if (p->retired && streq(p->name,v.name)) { discard(*p,w); }
    }
  }
  return Status::Ok;
}
Status transact(const InstallManifest& op,Stage* staged) {
  auto* v=(Version*)kzalloc(sizeof(Version));
  if (!v) { return Status::NoMemory; }
  auto* w=(Work*)kzalloc(sizeof(Work));
  if (!w) { kfree(v); return Status::NoMemory; }
  v->op=op;
  Status s=begin(*w);
  if (s==Status::Ok) { s=entry(*v,staged,*w); }
  finish(w);
  if (s!=Status::Ok) { release(v->backing); kfree(v); }
  return s;
}
