#include "write_internal.h"
namespace fs::ext2::write {
namespace {
struct Entry { u32 block=0,offset=0,key=0,record=0,used=0; };
bool same(const u8* p,u32 n,Name name) {
  if(n!=name.length) { return false; }
  for(u32 i=0;i<n;++i) { if(p[i]!=(u8)name.bytes[i]) { return false; } }
  return true;
}
Status scan(Transaction& tx,u8* in,Name name,Entry& found,Entry* space=nullptr,bool empty=false) {
  u64 size=length(in); u32 needed=(8+name.length+3)&~3u;
  for(u64 off=0;off<size;off+=tx.f.block_size) {
    u32 b=tx.map(in,off>>shift(tx.f),false); if(tx.status!=Status::Ok) { return tx.status; }
    if(!b) { return Status::Corrupt; }
    Status s=tx.read(b,tx.scratch); if(s!=Status::Ok) { return s; }
    for(u32 pos=0;pos<tx.f.block_size;) {
      const u8* p=tx.scratch+pos; u32 ino=r32(p),rec=r16(p+4);
      u32 n=tx.f.incompat&2?p[6]:r16(p+6),used=(8+n+3)&~3u;
      if(rec<12 || rec&3 || rec>tx.f.block_size-pos || n>255 || n>rec-8 || ino>tx.f.inodes || (ino && !n)) { return Status::Corrupt; }
      for(u32 i=0;ino && i<n;++i) { if(!p[8+i] || p[8+i]=='/') { return Status::Corrupt; } }
      if(ino && same(p+8,n,name)) { found={b,pos,ino,rec,used}; }
      bool dot=n==1 && p[8]=='.',dotdot=n==2 && p[8]=='.' && p[9]=='.';
      if(empty && ino && !dot && !dotdot) { return Status::NotEmpty; }
      if(space && !space->block && ((!ino && rec>=needed) || (ino && rec>=used+needed))) { *space={b,pos,ino,rec,ino?used:0}; }
      pos+=rec;
    }
  }
  return Status::Ok;
}
void record(Filesystem& f,u8* p,u32 key,u32 rec,Name name,NodeKind kind) {
  zero(p,rec); w32(p,key); w16(p+4,rec);
  if(f.incompat&2) { p[6]=(u8)name.length; p[7]=kind==NodeKind::Directory?2:1; }
  else { w16(p+6,name.length); }
  copy(p+8,name.bytes,name.length);
}
Status directory(Transaction& tx,u32 key,u8*& in,bool adding) {
  in=tx.inode(key); if(!in) { return tx.status; }
  if((r16(in)&0xf000)!=0x4000) { return tx.status=Status::NotDirectory; }
  if(!length(in) || (length(in)&(tx.f.block_size-1))) { return tx.status=Status::Corrupt; }
  tx.status=flags(in,adding); return tx.status;
}
Status demote(Transaction& tx,u32 key,u8* in) {
  if(!(r32(in+32)&0x1000)) { return Status::Ok; }
  w32(in+32,r32(in+32)&~0x1000u);
  return tx.checkpoint((u32)(inode_offset(tx.f,key)>>shift(tx.f)),100);
}
void phase(Transaction& tx,u32 block,u32 value) {
  for(auto* e=tx.edits;e;e=e->next) { if(e->block==block) { e->phase=value; return; } }
}
Status add(Transaction& tx,u8* parent,Name name,u32 key,NodeKind kind,Entry& placed) {
  Entry existing,space;
  Status s=scan(tx,parent,name,existing,&space); if(s!=Status::Ok) { return tx.status=s; }
  if(existing.key) { return tx.status=Status::Exists; }
  if(!space.block) {
    u64 old=length(parent);
    if(old>0xffffffffull-tx.f.block_size) { return tx.status=Status::FileTooLarge; }
    u32 b=tx.map(parent,old>>shift(tx.f),true); if(!b) { return tx.status; }
    u8* p=tx.block(b,0); if(!p) { return tx.status; }
    w16(p+4,tx.f.block_size); tx.checkpoint(b,0);
    phase(tx,b,6); length(parent,old+tx.f.block_size);
    space={b,0,0,tx.f.block_size,0};
  }
  u8* p=tx.block(space.block,6); if(!p) { return tx.status; }
  u32 at=space.offset;
  if(space.key) { w16(p+at+4,space.used); at+=space.used; }
  record(tx.f,p+at,key,space.record-space.used,name,kind);
  placed={space.block,at,key,space.record-space.used,(8+name.length+3)&~3u};
  return tx.status;
}
Status cut(Transaction& tx,const Entry& e,u32 when=6) {
  u8* p=tx.block(e.block,when); if(!p) { return tx.status; }
  w32(p+e.offset,0); return Status::Ok;
}
Status checkpoint_inode(Transaction& tx,u32 key,u32 when) {
  u32 b=(u32)(inode_offset(tx.f,key)>>shift(tx.f));
  Status s=tx.checkpoint(b,when); phase(tx,b,7); return s;
}
Status run(Transaction& tx,PublishBinding* binding=nullptr) {
  if(tx.begin()!=Status::Ok) { return tx.status; }
  tx.flush_phase(100);
  for(u32 p=0;p<=8 && tx.status==Status::Ok;++p) {
    if(p==6 && binding) { *binding=PublishBinding::Published; }
    tx.flush_phase(p);
  }
  if(tx.status==Status::Ok) { tx.refresh(); }
  return tx.status;
}
void attrs(const u8* p,BackendStat& out) {
  out={}; out.kind=(r16(p)&0xf000)==0x4000?NodeKind::Directory:NodeKind::Regular;
  out.size=length(p); out.mode=r16(p)&07777; out.uid=r16(p+2)|(u32)r16(p+120)<<16;
  out.gid=r16(p+24)|(u32)r16(p+122)<<16; out.links=r16(p+26);
  out.access_time=r32(p+8); out.change_time=r32(p+12); out.modify_time=r32(p+16); out.allocated_bytes=(u64)r32(p+28)*512;
}
struct Pending {
  Live* live=nullptr;
  ~Pending() { if(live) { delete_job(live->job); kfree(live); } }
  Status reserve(Filesystem& f,u32 key,BackendCallContext& call,u32 now) {
    live=(Live*)kzalloc(sizeof(Live)+f.inode_size); if(!live) { return Status::NoMemory; }
    live->raw=(u8*)(live+1); live->key=key; live->pins=1;
    live->job=new_job(f); if(!live->job) { return Status::NoMemory; }
    return prepare_job(*live->job,key,call,now);
  }
  void adopt(Filesystem& f,const u8* in,bool private_inode,CreatedNode& out) {
    copy(live->raw,in,f.inode_size); live->private_inode=private_inode;
    live->next=f.writer->live; f.writer->live=live;
    if(private_inode) { ++f.writer->session.private_inodes; }
    out.key=live->key; attrs(in,out.stat); ++ext2_inode_pins; live=nullptr;
  }
};
Status fresh(Transaction& tx,u32 parent,NodeKind kind,const BackendStat& a,u32 now,u32& key,u8*& in) {
  key=tx.allocate(true,kind==NodeKind::Directory); if(!key) { return tx.status; }
  in=tx.inode(key); if(!in) { return tx.status; }
  u32 generation=r32(in+100); if(generation==~0u) { return tx.status=Status::Limit; }
  zero(in,tx.f.inode_size); w32(in+100,generation+1);
  w16(in,(kind==NodeKind::Directory?0x4000:0x8000)|(a.mode&07777));
  w16(in+2,a.uid); w16(in+120,a.uid>>16); w16(in+24,a.gid); w16(in+122,a.gid>>16);
  w32(in+8,now); w32(in+12,now); w32(in+16,now);
  if(kind==NodeKind::Directory) {
    u32 b=tx.map(in,0,true); if(!b) { return tx.status; }
    u8* p=tx.block(b,0); if(!p) { return tx.status; }
    record(tx.f,p,key,12,{".",1},kind); record(tx.f,p+12,parent,tx.f.block_size-12,{"..",2},kind); length(in,tx.f.block_size);
  }
  return Status::Ok;
}
void mark_unlinked(Filesystem& f,Live* p) {
  if(p && !p->unlinked && !p->private_inode) { p->unlinked=true; ++f.writer->session.unlinked_pins; }
}
Status unlink_prepare(Transaction& tx,u32 key,u8* in,BackendCallContext& call,u32 now,Live*& live) {
  live=find(tx.f,key); if(!live) { return tx.status=Status::Corrupt; }
  if(!r16(in+26)) { return tx.status=Status::Corrupt; }
  return tx.status=prepare_job(*live->job,key,call,now);
}
}
Status stage(void* context,u64 parent,u64 observed,const BackendStat& a,CreatedNode& out,BackendCallContext& call) {
  auto& f=*(Filesystem*)context; Transaction tx(f); if(tx.status!=Status::Ok) { return tx.status; }
  u8* dir=nullptr; if(directory(tx,(u32)parent,dir,!observed)!=Status::Ok) { return tx.status; }
  u8* old=nullptr;
  if(observed) {
    old=tx.inode((u32)observed); if(!old) { return tx.status; }
    if((r16(old)&0xf000)!=0x8000) { return Status::NotSupported; }
    Status s=flags(old); if(s!=Status::Ok) { return s; }
    s=inline_attrs(f,old); if(s!=Status::Ok) { return s; }
  } else { Status s=parent_attrs(f,dir); if(s!=Status::Ok) { return s; } }
  u32 now=0; Status s=time_now(now); if(s!=Status::Ok) { return s; }
  u32 key=0; u8* in=nullptr;
  if(fresh(tx,(u32)parent,NodeKind::Regular,a,now,key,in)!=Status::Ok) { return tx.status; }
  Pending pending; s=pending.reserve(f,key,call,now); if(s!=Status::Ok) { return s; }
  if(old) {
    w32(in+32,r32(old+32)); u32 acl=r32(old+104);
    if(acl) {
      if(!usable(f,acl)) { return Status::Corrupt; }
      s=tx.read(acl,tx.scratch); bool ignored=false;
      if(s==Status::Ok) { s=validate_attrs(f,tx.scratch,ignored); }
      if(s!=Status::Ok) { return s; }
      // Allocation scans use scratch, so preserve the entire attribute block.
      u8* source=tx.block(acl,101); if(!source) { return tx.status; }
      u32 b=tx.allocate(); if(!b) { return tx.status; }
      u8* target=tx.block(b,0,true); if(!target) { return tx.status; }
      copy(target,source,f.block_size); w32(target+4,1); w32(in+104,b); tx.account(in,1);
    }
  }
  // Parent/old inode images are read-only participants in stage preparation.
  for(auto* e=tx.edits;e;e=e->next) {
    u32 ib=(u32)(inode_offset(f,key)>>shift(f));
    if(e->phase==5 && e->block!=ib) { e->phase=101; }
  }
  if(run(tx)==Status::Ok) { pending.adopt(f,in,true,out); }
  return tx.status;
}
MutationResult create(void* context,u64 parent,Name name,NodeKind kind,CreatedNode& out,BackendCallContext& call) {
  auto& f=*(Filesystem*)context; Transaction tx(f); if(tx.status!=Status::Ok) { return {tx.status,false}; }
  if(kind!=NodeKind::Regular && kind!=NodeKind::Directory) { return {Status::NotSupported,false}; }
  u8* dir=nullptr; if(directory(tx,(u32)parent,dir,true)!=Status::Ok) { return {tx.status,false}; }
  Entry existing; Status s=scan(tx,dir,name,existing); if(s!=Status::Ok || existing.key) { return {s!=Status::Ok?s:Status::Exists,false}; }
  s=parent_attrs(f,dir); if(s!=Status::Ok) { return {s,false}; }
  if(kind==NodeKind::Directory && r16(dir+26)==65535) { return {Status::Limit,false}; }
  u32 now=0; s=time_now(now); if(s!=Status::Ok) { return {s,false}; }
  demote(tx,(u32)parent,dir);
  BackendStat a{}; a.mode=kind==NodeKind::Directory?0755:0644;
  u32 key=0; u8* in=nullptr;
  if(fresh(tx,(u32)parent,kind,a,now,key,in)!=Status::Ok) { return {tx.status,false}; }
  Pending pending; s=pending.reserve(f,key,call,now); if(s!=Status::Ok) { return {s,false}; }
  Entry placed; add(tx,dir,name,key,kind,placed);
  checkpoint_inode(tx,key,5);
  if((inode_offset(f,key)>>shift(f))!=(inode_offset(f,(u32)parent)>>shift(f))) { checkpoint_inode(tx,(u32)parent,5); }
  w16(in+26,kind==NodeKind::Directory?2:1);
  if(kind==NodeKind::Directory) { w16(dir+26,r16(dir+26)+1); }
  w32(dir+12,now); w32(dir+16,now);
  if(run(tx)==Status::Ok) { pending.adopt(f,in,false,out); }
  return {tx.status,tx.effects};
}
MutationResult remove(void* context,u64 parent,Name name,NodeKind kind,BackendCallContext& call) {
  auto& f=*(Filesystem*)context; Transaction tx(f); if(tx.status!=Status::Ok) { return {tx.status,false}; }
  u8* dir=nullptr; if(directory(tx,(u32)parent,dir,false)!=Status::Ok) { return {tx.status,false}; }
  Entry found; Status s=scan(tx,dir,name,found); if(s!=Status::Ok || !found.key) { return {s!=Status::Ok?s:Status::NotFound,false}; }
  u8* in=tx.inode(found.key); if(!in) { return {tx.status,false}; }
  bool isdir=(r16(in)&0xf000)==0x4000;
  if(isdir!=(kind==NodeKind::Directory)) { return {isdir?Status::IsDirectory:Status::NotDirectory,false}; }
  if(!isdir && (r16(in)&0xf000)!=0x8000) { return {Status::NotSupported,false}; }
  s=flags(in); if(s!=Status::Ok) { return {s,false}; }
  if(isdir) {
    Entry up; s=scan(tx,in,{"..",2},up,nullptr,true);
    if(s!=Status::Ok || up.key!=parent || r16(in+26)!=2 || r16(dir+26)<2) { return {s!=Status::Ok?s:Status::Corrupt,false}; }
  }
  u32 now=0; s=time_now(now); if(s!=Status::Ok) { return {s,false}; }
  Live* live=nullptr; if(unlink_prepare(tx,found.key,in,call,now,live)!=Status::Ok) { return {tx.status,false}; }
  demote(tx,(u32)parent,dir);
  w16(in+26,isdir?0:r16(in+26)-1); w32(in+12,now);
  checkpoint_inode(tx,found.key,5); cut(tx,found);
  if(isdir) { w16(dir+26,r16(dir+26)-1); }
  w32(dir+12,now); w32(dir+16,now);
  phase(tx,(u32)(inode_offset(f,(u32)parent)>>shift(f)),7);
  if(run(tx)==Status::Ok && !r16(in+26)) { mark_unlinked(f,live); }
  return {tx.status,tx.effects};
}
MutationResult rename(void* context,u64 source,Name name,u64 target,Name newname,BackendCallContext&) {
  auto& f=*(Filesystem*)context; Transaction tx(f); if(tx.status!=Status::Ok) { return {tx.status,false}; }
  u8* src=nullptr; u8* dst=nullptr;
  if(directory(tx,(u32)source,src,false)!=Status::Ok || directory(tx,(u32)target,dst,true)!=Status::Ok) { return {tx.status,false}; }
  Entry old,exists; Status s=scan(tx,src,name,old); if(s==Status::Ok) { s=scan(tx,dst,newname,exists); }
  if(s!=Status::Ok || !old.key || exists.key) { return {s!=Status::Ok?s:!old.key?Status::NotFound:Status::Exists,false}; }
  u8* in=tx.inode(old.key); if(!in) { return {tx.status,false}; }
  s=flags(in); if(s!=Status::Ok) { return {s,false}; }
  bool isdir=(r16(in)&0xf000)==0x4000;
  if(!isdir && (r16(in)&0xf000)!=0x8000) { return {Status::NotSupported,false}; }
  Entry up;
  if(isdir && source!=target) {
    s=scan(tx,in,{"..",2},up);
    if(s!=Status::Ok || up.key!=source || r16(src+26)<2 || r16(dst+26)==65535) { return {s!=Status::Ok?s:Status::Corrupt,false}; }
  }
  u32 now=0; s=time_now(now); if(s!=Status::Ok) { return {s,false}; }
  demote(tx,(u32)source,src); if(source!=target) { demote(tx,(u32)target,dst); }
  Entry added; add(tx,dst,newname,old.key,isdir?NodeKind::Directory:NodeKind::Regular,added);
  if(tx.status!=Status::Ok) { return {tx.status,false}; }
  tx.checkpoint(added.block,6); phase(tx,added.block,8);
  cut(tx,old,8);
  checkpoint_inode(tx,(u32)target,5);
  if(isdir && source!=target) {
    u8* p=tx.block(up.block,7); if(p) { w32(p+up.offset,(u32)target); }
    w16(src+26,r16(src+26)-1); w16(dst+26,r16(dst+26)+1);
  }
  w32(src+12,now); w32(src+16,now); w32(dst+12,now); w32(dst+16,now); w32(in+12,now);
  phase(tx,(u32)(inode_offset(f,(u32)source)>>shift(f)),7);
  phase(tx,(u32)(inode_offset(f,old.key)>>shift(f)),7);
  run(tx); return {tx.status,tx.effects};
}
PublishResult publish(void* context,u64 parent,Name name,u64 private_key,BackendCallContext& call) {
  auto& f=*(Filesystem*)context; Transaction tx(f); PublishBinding binding=PublishBinding::NotPublished;
  if(tx.status!=Status::Ok) { return {tx.status,binding,false}; }
  u8* dir=nullptr; if(directory(tx,(u32)parent,dir,true)!=Status::Ok) { return {tx.status,binding,false}; }
  Entry old; Status s=scan(tx,dir,name,old); if(s!=Status::Ok) { return {s,binding,false}; }
  auto* staged=find(f,private_key); if(!staged || !staged->private_inode) { return {Status::Invalid,binding,false}; }
  u8* in=tx.inode((u32)private_key); if(!in) { return {tx.status,binding,false}; }
  u8* previous=nullptr; Live* oldlive=nullptr; u32 now=0;
  s=time_now(now); if(s!=Status::Ok) { return {s,binding,false}; }
  if(old.key) {
    s=flags(dir); if(s!=Status::Ok) { return {s,binding,false}; }
    previous=tx.inode(old.key); if(!previous) { return {tx.status,binding,false}; }
    s=flags(previous); if(s!=Status::Ok) { return {s,binding,false}; }
    if((r16(previous)&0xf000)!=0x8000) { return {Status::NotSupported,binding,false}; }
    if(unlink_prepare(tx,old.key,previous,call,now,oldlive)!=Status::Ok) { return {tx.status,binding,false}; }
  } else { s=parent_attrs(f,dir); if(s!=Status::Ok) { return {s,binding,false}; } }
  demote(tx,(u32)parent,dir);
  if(old.key) {
    w16(in+26,1); checkpoint_inode(tx,(u32)private_key,5);
    u8* p=tx.block(old.block,6); if(p) { w32(p+old.offset,(u32)private_key); }
    w16(previous+26,r16(previous+26)-1); w32(previous+12,now);
    phase(tx,(u32)(inode_offset(f,old.key)>>shift(f)),7);
  } else {
    Entry added; add(tx,dir,name,(u32)private_key,NodeKind::Regular,added);
    checkpoint_inode(tx,(u32)private_key,5);
    if((inode_offset(f,(u32)parent)>>shift(f))!=(inode_offset(f,(u32)private_key)>>shift(f))) { checkpoint_inode(tx,(u32)parent,5); }
    w16(in+26,1);
  }
  w32(dir+12,now); w32(dir+16,now); phase(tx,(u32)(inode_offset(f,(u32)parent)>>shift(f)),7);
  run(tx,&binding);
  if(binding==PublishBinding::Published) { staged->private_inode=false; --f.writer->session.private_inodes; }
  if(tx.status==Status::Ok && previous && !r16(previous+26)) { mark_unlinked(f,oldlive); }
  return {tx.status,binding,tx.effects};
}
}
