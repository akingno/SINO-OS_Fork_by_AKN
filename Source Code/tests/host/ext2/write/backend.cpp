#define main ext2_state_checks
#include "state.cpp"
#undef main
#include "../../../../src32/fs/ext2/write_internal.h"
#include "../../../../src32/fs/ext2/mount.h"
struct Writable {
  Media media; ext::Mounted mounted; ext::Filesystem& fs=mounted.filesystem;
  MountRef& mount=mounted.mount; volume::Claims claims; NodeRef root;
  Writable(const std::string& dir,const char* name="ext2-1024") {
    std::ifstream input(dir+"/"+name+".img",std::ios::binary); assert(input.good());
    media.bytes.assign(std::istreambuf_iterator<char>(input),{});
    volume::Inventory inventory{&media,[](void* p,u32,fs::block::Device& out) {
      auto& m=*(Media*)p; out={1,m.bytes.size()/512,512,false,p,{Media::read,Media::write,Media::flush}}; return Status::Ok;
    },1};
    volume::Policy policy; policy.allow_raw=true; policy.readonly=false;
    OK(ext::mount(inventory,policy,claims,mounted)); OK(vfs::root(mount,root));
  }
  u32 drain(bool failure=false) {
    u32 turns=0; while(auto* job=take_reclaim()) {
      assert(++turns<1000000); mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
      auto r=run_reclaim_batch(job->mount,*job,budget); assert(budget.used<=64);
      if(!failure) assert(r.disposition!=ReclaimDisposition::Failed);
    }
    return turns;
  }
  ~Writable() { release(root); drain(wr::guard(fs)!=Status::Ok); OK(detach_mount(mount)); OK(unregister_backend(mount)); ext::close(fs); OK(claims.release(mounted.selected.claim)); }
  void commit() { u64 sequence=0; OK(vfs::commit(root,sequence)); assert(sequence); }
  void save(const std::string& dir,const std::string& name) {
    drain(); commit(); assert(media.bytes[1082]&1);
    dump(dir,"result-"+name);
  }
  void dump(const std::string& dir,const std::string& name) { std::ofstream out(dir+"/"+name+".img",std::ios::binary); out.write((char*)media.bytes.data(),media.bytes.size()); assert(out.good()); }
};
struct Parent {
  ParentPath path;
  Parent(Writable& f,NodeRef& dir,const char* name) {
    OK(retain(f.mount,path.parent.mount)); OK(retain(dir,path.parent.node));
    path.name_length=(u32)std::strlen(name); assert(path.name_length<=255); std::memcpy(path.final_name,name,path.name_length);
  }
  ~Parent() { release(path); }
};
static Name named(const char* name) { return {name,(u32)std::strlen(name)}; }
static void make(Writable& f,NodeRef& dir,const char* name,NodeRef& out,NodeKind kind=NodeKind::Regular) {
  Parent p(f,dir,name); NodeReservation reserve; OK(reserve_node(dir,kind,reserve)); OK(create(p.path,kind,reserve,out));
}
static void erase(Writable& f,NodeRef& dir,const char* name,NodeKind kind=NodeKind::Regular) { Parent p(f,dir,name); OK(remove(p.path,kind)); }
static void put(NodeRef& file,u64 offset,const std::string& bytes) { auto r=write_at(file,offset,bytes.data(),(u32)bytes.size()); OK(r.status); assert(r.bytes==bytes.size()); }
static std::string get(NodeRef& file,u64 offset,u32 n) { std::string s(n,'?'); auto r=read_at(file,offset,s.data(),n); OK(r.status); s.resize(r.bytes); return s; }
static void backend_pass(const char* id) { assert(!allocations && !ext2_inode_pins && !ext2_temporary_buffers); std::printf("PASS ext2.write.%s\n",id); std::fflush(stdout); }
static void formats(const std::string& dir) {
  for(const char* name:{"ext2-1024","ext2-2048","ext2-4096","rev0","plain","stride512"}) {
    Writable f(dir,name); NodeRef file; make(f,f.root,"sino-data",file);
    std::string expected; for(u32 i=0;i<7;++i) { std::string part(64000,(char)('A'+i)); put(file,expected.size(),part); expected+=part; }
    for(u32 off=0;off<expected.size();off+=64000) assert(get(file,off,64000)==expected.substr(off,64000));
    NodeStat st{}; OK(stat(file,st)); assert(st.size==expected.size() && st.links==1 && st.mode==0644);
    release(file); f.save(dir,name);
  }
}
static void sparse(const std::string& dir) {
  for(const char* name:{"ext2-1024","ext2-2048","ext2-4096","rev0"}) {
    Writable f(dir,name); NodeRef file; make(f,f.root,"sino-sparse",file); u64 n=f.fs.block_size/4;
    std::vector<u64> offsets={0,11ull*f.fs.block_size+17,12ull*f.fs.block_size+23,(12+n)*f.fs.block_size+29,(12+n+n*n)*f.fs.block_size+31,0x100000000ull+41};
    for(auto off:offsets) put(file,off,"wide");
    for(auto off:offsets) assert(get(file,off,4)=="wide");
    assert(get(file,100,100)==std::string(100,0));
    put(file,0,std::string(900,'T')); OK(truncate(file,5));
    NodeStat tail_stat{}; OK(stat(file,tail_stat));
    const u32 tail_block=wr::r32(wr::find(f.fs,tail_stat.identity.object_key)->raw+40);
    for(u32 i=5;i<f.fs.block_size;++i) {
      assert(f.media.bytes[(u64)tail_block*f.fs.block_size+i]==0);
    }
    OK(truncate(file,19)); f.drain(); OK(truncate(file,100000)); assert(get(file,19,65536)==std::string(65536,0));
    put(file,17,"tail"); OK(truncate(file,18)); OK(truncate(file,22)); assert(get(file,17,5)==std::string("t\0\0\0\0",5));
    release(file); f.save(dir,std::string(name)+"-sparse");
  }
  for(bool grow:{false,true}) {
    Writable f(dir); NodeRef file; make(f,f.root,"stale-tail",file); put(file,0,"abc");
    NodeStat st{}; OK(stat(file,st)); auto* live=wr::find(f.fs,st.identity.object_key);
    const u32 block=wr::r32(live->raw+40);
    std::memset(f.media.bytes.data()+(u64)block*f.fs.block_size+3,0xa5,f.fs.block_size-3);
    if(grow) { OK(truncate(file,900)); } else { put(file,899,"Z"); }
    assert(get(file,3,grow?897:896)==std::string(grow?897:896,0));
    if(!grow) { assert(get(file,899,1)=="Z"); }
    release(file); f.save(dir,grow?"stale-grow":"stale-write");
  }

}
static void directories(const std::string& dir) {
  Writable f(dir); NodeRef a,b,file,child; make(f,f.root,"sino-a",a,NodeKind::Directory); make(f,f.root,"sino-b",b,NodeKind::Directory);
  make(f,a,"item",file); put(file,0,"rename data"); make(f,a,"child",child,NodeKind::Directory);
  { Parent from(f,a,"child"),to(f,b,"moved"); OK(rename(from.path,to.path)); }
  { Parent from(f,a,"item"),to(f,b,"renamed"); OK(rename(from.path,to.path)); }
  NodeRef opened; OK(lookup(b,named("renamed"),opened)); assert(get(opened,0,100)=="rename data"); release(opened);
  { Parent nonempty(f,f.root,"sino-b"); EQ(remove(nonempty.path,NodeKind::Directory),Status::NotEmpty); }
  release(child); release(file); erase(f,b,"renamed"); erase(f,b,"moved",NodeKind::Directory); release(a); release(b);
  erase(f,f.root,"sino-a",NodeKind::Directory); erase(f,f.root,"sino-b",NodeKind::Directory); f.save(dir,"directories");
}
static void replacement(const std::string& dir) {
  Writable f(dir); NodeRef old; make(f,f.root,"sino-target",old); put(old,0,"old payload");
  Parent p(f,f.root,"sino-target"); NodeStat st{}; OK(stat(old,st)); Stage s;
  OK(stage(p.path,Expectation::Present,&old,st.change,s)); auto w=write_at(s,0,"new payload",11); OK(w.status); assert(w.bytes==11);
  OK(publish(s)); OK(commit(s)); assert(get(old,0,20)=="old payload"); assert(!(f.media.bytes[1082]&1));
  f.dump(dir,"crash-published");
  NodeRef fresh; OK(lookup(f.root,named("sino-target"),fresh)); assert(get(fresh,0,20)=="new payload");
  release(fresh); release(s); release(old);
  NodeRef original,alias; OK(lookup(f.root,named("hello"),original)); OK(lookup(f.root,named("alias"),alias));
  NodeStat original_stat{},alias_stat{}; OK(stat(original,original_stat)); OK(stat(alias,alias_stat)); assert(original_stat.identity==alias_stat.identity);
  std::string original_bytes=get(alias,0,128);
  { Parent target(f,f.root,"hello"); Stage replacement;
    OK(stage(target.path,Expectation::Present,&original,original_stat.change,replacement));
    auto r=write_at(replacement,0,"hardlink replacement",20); OK(r.status); OK(publish(replacement)); release(replacement);
  }
  assert(get(alias,0,128)==original_bytes && get(original,0,128)==original_bytes);
  release(alias); release(original); f.save(dir,"publish");
}
static void cancellation(const std::string& dir) {
  Writable f(dir); u32 blocks=wr::r32(f.media.bytes.data()+1036),inodes=wr::r32(f.media.bytes.data()+1040);
  { Parent p(f,f.root,"sino-cancel"); Stage s; OK(stage(p.path,Expectation::Absent,nullptr,0,s)); auto r=write_at(s,900000,"cancel",6); OK(r.status); f.dump(dir,"crash-stage"); release(s); }
  f.drain(); assert(f.media.bytes[1082]&1); assert(blocks==wr::r32(f.media.bytes.data()+1036) && inodes==wr::r32(f.media.bytes.data()+1040));
  NodeRef file; make(f,f.root,"sino-unlink",file); put(file,0,"still open"); erase(f,f.root,"sino-unlink"); assert(get(file,0,30)=="still open");
  put(file,900000,"unlinked write"); assert(get(file,900000,14)=="unlinked write"); OK(truncate(file,7));
  f.commit(); assert(!(f.media.bytes[1082]&1)); release(file); f.drain(); assert(f.media.bytes[1082]&1); f.save(dir,"cancel");
}
static void attributes(const std::string& dir) {
  {
    Writable f(dir,"default-acl"); NodeRef parent; OK(lookup(f.root,named("default-parent"),parent));
    auto before=f.media.bytes; Parent p(f,parent,"blocked"); Stage staged;
    EQ(stage(p.path,Expectation::Absent,nullptr,0,staged),Status::NotSupported);
    NodeReservation reserve; NodeRef created; OK(reserve_node(parent,NodeKind::Regular,reserve));
    EQ(create(p.path,NodeKind::Regular,reserve,created),Status::NotSupported); release(reserve);
    assert(f.media.bytes==before);
    NodeRef existing; make(f,f.root,"acl-rename",existing); put(existing,0,"before");
    { Parent source(f,f.root,"acl-rename"),target(f,parent,"existing"); OK(rename(source.path,target.path));
      NodeStat stat{}; OK(vfs::stat(existing,stat)); Stage replacement; OK(stage(target.path,Expectation::Present,&existing,stat.change,replacement));
      auto r=write_at(replacement,0,"after",5); OK(r.status); OK(publish(replacement)); release(replacement);
    }
    release(existing); release(parent); f.save(dir,"default-acl");
  }
  {
    Writable f(dir,"inline"); NodeRef old; OK(lookup(f.root,named("hello"),old)); NodeStat st{}; OK(stat(old,st));
    auto* live=wr::find(f.fs,st.identity.object_key); EQ(wr::inline_attrs(f.fs,live->raw),Status::NotSupported);
    std::vector<u8> tail(live->raw+128,live->raw+f.fs.inode_size); auto before=f.media.bytes;
    Parent p(f,f.root,"hello"); Stage staged; EQ(stage(p.path,Expectation::Present,&old,st.change,staged),Status::NotSupported); assert(f.media.bytes==before);
    put(old,0,"inline kept"); OK(truncate(old,7)); assert(std::equal(tail.begin(),tail.end(),live->raw+128));
    release(old); f.save(dir,"inline");
  }
  Writable f(dir,"attrs"); NodeRef old; OK(lookup(f.root,named("hello"),old)); NodeStat st{}; OK(stat(old,st));
  Parent p(f,f.root,"hello"); Stage s; OK(stage(p.path,Expectation::Present,&old,st.change,s));
  auto w=write_at(s,0,"attributes preserved",20); OK(w.status); OK(publish(s)); release(s); release(old); f.drain();
  erase(f,f.root,"second"); f.save(dir,"attrs");
}
static void indexed(const std::string& dir) {
  Writable f(dir); NodeRef folder; OK(lookup(f.root,named("indexed"),folder));
  NodeRef file; make(f,folder,"sino-indexed",file); put(file,0,"indexed insert"); release(file);
  NodeStat st{}; OK(stat(folder,st)); auto* live=wr::find(f.fs,st.identity.object_key); assert(live && !(wr::r32(live->raw+32)&0x1000));
  release(folder); f.save(dir,"indexed");
}
static void flags_test(const std::string& dir) {
  Writable f(dir); NodeRef file; make(f,f.root,"sino-flags",file); NodeStat st{}; OK(stat(file,st)); auto* live=wr::find(f.fs,st.identity.object_key);
  wr::w32(live->raw+32,0x10); wr::w32(f.media.bytes.data()+wr::inode_offset(f.fs,live->key)+32,0x10); auto before=f.media.bytes;
  // Mutators must inspect the same authoritative pinned inode as readers.
  auto r=write_at(file,0,"x",1); EQ(r.status,Status::Denied); assert(f.media.bytes==before);
  wr::w32(live->raw+32,0x20); wr::w32(f.media.bytes.data()+wr::inode_offset(f.fs,live->key)+32,0x20); r=write_at(file,0,"x",1); EQ(r.status,Status::Denied);
  r=append(file,"append",6); OK(r.status); assert(get(file,0,10)=="append");
  for(u32 flag:{0x8u,0x10000u,0x4u,0x80000u}) {
    wr::w32(live->raw+32,flag); wr::w32(f.media.bytes.data()+wr::inode_offset(f.fs,live->key)+32,flag); auto snapshot=f.media.bytes;
    r=write_at(file,0,"x",1); EQ(r.status,Status::NotSupported); assert(f.media.bytes==snapshot);
  }
  wr::w32(live->raw+32,0); release(file);
}
static void space_test(const std::string& dir) {
  for(u32 kind=0;kind<4;++kind) {
    Writable f(dir,kind==3?"attrs":"ext2-1024"); NodeRef file;
    if(kind==2) {
      make(f,f.root,"full-directory",file,NodeKind::Directory);
      for(u32 i=0;i<3;++i) { NodeRef n; std::string name(255,(char)('a'+i)); make(f,file,name.c_str(),n); release(n); }
    } else if(kind==3) { OK(lookup(f.root,named("hello"),file)); }
    else { make(f,f.root,"sino-space",file); }
    f.commit();
    for(u32 g=0;g<f.fs.group_count;++g) {
      const u32 bitmap=kind==1?f.fs.groups[g].inode_bitmap:f.fs.groups[g].bitmap;
      std::memset(f.media.bytes.data()+(u64)bitmap*f.fs.block_size,255,f.fs.block_size);
    }
    auto before=f.media.bytes;
    if(kind==0) { auto r=write_at(file,0,"x",1); EQ(r.status,Status::NoSpace); assert(!r.bytes); }
    else if(kind==1 || kind==2) {
      std::string name(kind==2?255:5,'z'); Parent p(f,kind==2?file:f.root,name.c_str());
      NodeReservation reserve; NodeRef out; OK(reserve_node(p.path.parent.node,NodeKind::Regular,reserve));
      EQ(create(p.path,NodeKind::Regular,reserve,out),Status::NoSpace); release(reserve);
    } else {
      NodeStat st{}; OK(stat(file,st)); Parent p(f,f.root,"hello"); Stage stage;
      EQ(vfs::stage(p.path,Expectation::Present,&file,st.change,stage),Status::NoSpace); release(stage);
    }
    assert(before==f.media.bytes); release(file);
  }
}
static void memory_test(const std::string& dir) {
  for(u32 op=0;op<6;++op) {
    bool completed=false;
    for(int limit=0;limit<180 && !completed;++limit) {
      Writable f(dir); NodeRef file; make(f,f.root,"sino-memory",file); put(file,500000,"old");
      Parent from(f,f.root,"sino-memory"),to(f,f.root,"memory-target"); Stage staged;
      if(op==3) { OK(stage(to.path,Expectation::Absent,nullptr,0,staged)); OK(write_at(staged,0,"new",3).status); }
      f.commit(); auto before=f.media.bytes; NodeRef out; NodeReservation reserve;
      fail_alloc=limit; Status result;
      if(op==0) { result=write_at(file,900000,"memory",6).status; }
      else if(op==1) {
        result=reserve_node(f.root,NodeKind::Regular,reserve);
        if(result==Status::Ok) { result=create(to.path,NodeKind::Regular,reserve,out); }
      } else if(op==2) { result=rename(from.path,to.path); }
      else if(op==3) { result=publish(staged); }
      else if(op==4) { result=truncate(file,17); }
      else { result=remove(from.path,NodeKind::Regular); }
      fail_alloc=-1;
      if(result==Status::NoMemory) { assert(before==f.media.bytes); }
      else { OK(result); completed=true; }
      release(reserve); release(out); release(staged); release(file);
    }
    assert(completed);
  }
}
static void faults(const std::string& dir) {
  bool partial=false;
  for(u32 fail=1;fail<=30;++fail) {
    Writable f(dir); NodeRef file; make(f,f.root,"sino-prefix",file); put(file,0,std::string(900,'a')); f.commit();
    f.media.fail_command=f.media.commands+fail; auto r=write_at(file,0,std::string(900,'b').data(),900);
    if(r.status==Status::Ok) { release(file); break; }
    EQ(r.status,Status::Io); if(r.bytes && r.bytes<900) partial=true;
    assert(r.bytes<=900);
    const auto* live=f.fs.writer->live; assert(live && live->key!=2);
    const u32 block=wr::r32(live->raw+40);
    for(u32 i=0;i<r.bytes;++i) { assert(f.media.bytes[(u64)block*f.fs.block_size+i]=='b'); }
    release(file);
  }
  assert(partial);
  u32 boundaries=0;
  { Writable f(dir); NodeRef file; make(f,f.root,"sino-fault",file); f.commit(); u32 start=f.media.commands; put(file,900000,"fault"); boundaries=f.media.commands-start; release(file); }
  assert(boundaries>10);
  for(u32 fail=1;fail<=boundaries;++fail) {
    Writable f(dir); NodeRef file; make(f,f.root,"sino-fault",file); f.commit(); f.media.fail_command=f.media.commands+fail;
    auto r=write_at(file,900000,"fault",5); EQ(r.status,Status::Io); assert(wr::guard(f.fs)==Status::Io);
    u32 writes=f.media.writes,flushes=f.media.flushes; NodeStat st{}; EQ(stat(file,st),Status::Io); u64 seq=0; EQ(vfs::commit(f.root,seq),Status::Io);
    assert(writes==f.media.writes && flushes==f.media.flushes); release(file);
  }
}
static void publish_faults(const std::string& dir) {
  u32 boundaries=0, binding=0;
  for(u32 fail=0;;++fail) {
    Writable f(dir); NodeRef old; make(f,f.root,"sino-pfault",old); put(old,0,"old"); NodeStat st{}; OK(stat(old,st));
    Parent p(f,f.root,"sino-pfault"); Stage s; OK(stage(p.path,Expectation::Present,&old,st.change,s)); auto w=write_at(s,0,"new",3); OK(w.status);
    const u32 block=wr::r32(wr::find(f.fs,2)->raw+40);
    f.media.watch_begin=block*(f.fs.block_size/512); f.media.watch_end=f.media.watch_begin+f.fs.block_size/512;
    u32 start=f.media.commands; if(fail) f.media.fail_command=start+fail;
    Status result=publish(s); StageInfo info{}; OK(stage_info(s,info));
    if(!fail) { OK(result); boundaries=f.media.commands-start; binding=f.media.watch_first-start; assert(binding && info.published); }
    else { EQ(result,Status::Io); assert(wr::guard(f.fs)==Status::Io); assert(info.published==(fail>=binding)); }
    release(s); release(old); f.drain(fail!=0);
    if(fail==boundaries) break;
  }
}
static void reclaim_faults(const std::string& dir) {
  Writable f(dir); NodeRef file; make(f,f.root,"sino-reclaim",file); put(file,900000,"reclaim"); erase(f,f.root,"sino-reclaim");
  ReleaseFence fence; ReclaimSink sink(fence); release(file,sink); fence.seal(); assert(fence.inspect().pending==1);
  f.media.fail_command=f.media.commands+1; f.drain(true);
  auto state=fence.inspect(); assert(!state.pending && state.error==Status::Io && f.fs.writer->session.repair_records);
}
static void reclaim_interleave(const std::string& dir,const char* format) {
  Writable f(dir,format); NodeRef first,second;
  make(f,f.root,"reclaim-first",first); make(f,f.root,"reclaim-second",second);
  f.commit(); const u32 free_before=wr::r32(f.media.bytes.data()+1036);
  const std::string data(65536,'I');
  for(u32 at=0;at<1024*1024;at+=data.size()) { put(first,at,data); put(second,at,data); }
  erase(f,f.root,"reclaim-first"); release(first);
  for(u32 turn=0;turn<3;++turn) {
    auto* job=take_reclaim(); assert(job);
    mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
    auto result=run_reclaim_batch(job->mount,*job,budget);
    assert(result.disposition==ReclaimDisposition::More && budget.used<=64);
  }
  // The truncate preflight overwrites shared scratch while the first job waits.
  OK(truncate(second,0)); f.drain();
  assert(wr::r32(f.media.bytes.data()+1036)==free_before);
  release(second); f.save(dir,std::string(format)+"-reclaim-interleave");
}
static void performance(const std::string& dir) {
  std::ofstream evidence(dir+"/performance.txt");
  for(const char* format:{"ext2-1024","ext2-4096"}) {
    reclaim_interleave(dir,format);
    Writable f(dir,format); NodeRef file; make(f,f.root,"performance",file);
    std::string data(65536,'P');
    for(u32 at=0;at<4*1024*1024;at+=data.size()) { put(file,at,data); }
    f.commit(); u32 reads=f.media.reads; OK(truncate(file,0));
    evidence<<format<<" truncate-4MiB reads="<<f.media.reads-reads<<"\n";
    assert(f.media.reads-reads<160); f.drain();
    for(u32 at=0;at<1024*1024;at+=data.size()) { put(file,at,data); }
    erase(f,f.root,"performance"); release(file);
    u32 flush=f.media.flushes; reads=f.media.reads; u32 turns=f.drain();
    evidence<<format<<" delete-1MiB turns="<<turns<<" reads="<<f.media.reads-reads<<" flushes="<<f.media.flushes-flush<<"\n";
    assert(turns<100 && f.media.flushes-flush<110 && f.media.reads-reads<2500);
    assert(f.media.bytes[1082]&1); f.save(dir,std::string(format)+"-performance");
  }
  Writable f(dir); NodeRef file; make(f,f.root,"allocator-cursor",file); f.commit();
  assert(f.fs.group_count>1);
  u32 reusable=0;
  for(u32 g=0;g+1<f.fs.group_count;++g) {
    u8* bitmap=f.media.bytes.data()+(u64)f.fs.groups[g].bitmap*f.fs.block_size;
    if(!g) {
      for(u32 i=0;i<f.fs.per_group;++i) {
        const u32 key=f.fs.first+i;
        if(!(bitmap[i/8]&(1u<<(i%8))) && wr::usable(f.fs,key)) { reusable=key; break; }
      }
    }
    std::memset(bitmap,255,f.fs.block_size);
  }
  u32 reads=f.media.reads; put(file,0,std::string(65536,'G'));
  evidence<<"full-groups append reads="<<f.media.reads-reads<<"\n";
  assert(f.media.reads-reads<128 && f.fs.writer->block_group==f.fs.group_count-1);
  u32 writes=f.media.writes,flush=f.media.flushes; reads=f.media.reads; f.commit();
  evidence<<"commit reads="<<f.media.reads-reads<<" writes="<<f.media.writes-writes<<" flushes="<<f.media.flushes-flush<<"\n";
  assert(f.media.reads-reads==2 && f.media.writes-writes==2 && f.media.flushes-flush==2);
  auto* bitmap=f.media.bytes.data()+(u64)f.fs.groups[f.fs.group_count-1].bitmap*f.fs.block_size;
  std::memset(bitmap,255,f.fs.block_size); assert(reusable);
  bitmap=f.media.bytes.data()+(u64)f.fs.groups[0].bitmap*f.fs.block_size;
  u32 bit=reusable-f.fs.first; bitmap[bit/8]&=~(1u<<(bit%8));
  put(file,65536,"R"); assert(f.fs.writer->block_group==0); release(file);
}
int backend_checks(int argc,char** argv) {
  assert(argc==2 || argc==3); std::string dir=argv[1];
  if(argc==3) { Writable f(dir,"linux-roundtrip"); NodeRef file; OK(lookup(f.root,named("linux-added"),file)); assert(get(file,0,100)=="Linux to SINO\n"); release(file); return 0; }
  ext2_state_checks(argc,argv);
  formats(dir); backend_pass("formats"); sparse(dir); backend_pass("sparse-truncate");
  directories(dir); backend_pass("directories"); replacement(dir); backend_pass("publish");
  cancellation(dir); backend_pass("orphan-cleanup"); attributes(dir); backend_pass("attributes");
  indexed(dir); backend_pass("indexed"); flags_test(dir); backend_pass("flags");
  space_test(dir); backend_pass("no-space"); memory_test(dir); backend_pass("no-memory");
  faults(dir); backend_pass("write-failures"); publish_faults(dir); backend_pass("publish-failures");
  reclaim_faults(dir); backend_pass("reclaim-failure");
  performance(dir); backend_pass("performance");
  return 0;
}
#ifndef EXT2_WRITE_SUPPORT_ONLY
int main(int argc,char** argv) { return backend_checks(argc,argv); }
#endif
