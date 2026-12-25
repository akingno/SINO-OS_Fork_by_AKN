#include "write_internal.h"
namespace fs::ext2::write {
namespace {
Status regular(Transaction& tx,u64 key,u8*& in,bool append=false) {
  if(tx.status!=Status::Ok) { return tx.status; }
  in=tx.inode((u32)key); if(!in) { return tx.status; }
  u32 type=r16(in)&0xf000;
  if(type!=0x8000) { return tx.status=type==0x4000?Status::IsDirectory:Status::NotSupported; }
  return tx.status=flags(in,false,append);
}
Status run(Transaction& tx,u64 size) {
  if(tx.begin()!=Status::Ok) { return tx.status; }
  tx.status=upgrade_large(tx.f,size); if(tx.status!=Status::Ok) { return tx.status; }
  // A preflight allocation may contain an older superblock image.
  for(auto* e=tx.edits;e;e=e->next) { if(e->block==(1024u>>shift(tx.f))) {
    u8* p=e->bytes+(1024&(tx.f.block_size-1));
    w32(p+100,tx.f.ro_compat); w32(p+76,tx.f.revision);
    if(tx.f.revision) { w32(p+84,tx.f.first_inode); w16(p+88,tx.f.inode_size); }
  } }
  for(u32 phase=0;phase<=5 && tx.status==Status::Ok;++phase) { tx.flush_phase(phase); }
  if(tx.status==Status::Ok) { tx.refresh(); }
  return tx.status;
}
Status zero_tail(Transaction& tx,u8* in,u64 from) {
  u32 within=(u32)(from&(tx.f.block_size-1)); if(!within) { return Status::Ok; }
  u32 b=tx.map(in,from>>shift(tx.f),false); if(tx.status!=Status::Ok) { return tx.status; }
  if(b) { u8* p=tx.block(b,0); if(!p) { return tx.status; } zero(p+within,tx.f.block_size-within); }
  return Status::Ok;
}
// Count detached trees before any write. This walk has four fixed frames and
// reuses scratch; memory use is independent of the file's physical size.
Status count_tree(Transaction& tx,TreeRoot root,u32& count) {
  struct Frame { u32 b,depth,next; } stack[4]{};
  stack[0]={root.block,root.depth,0}; u32 level=0;
  for(;;) {
    auto& frame=stack[level];
    if(!usable(tx.f,frame.b)) { return Status::Corrupt; }
    if(frame.depth && frame.next<tx.f.block_size/4) {
      u8* buffer=tx.f.writer->scratch+level*tx.f.block_size;
      if(!frame.next) { Status s=tx.read(frame.b,buffer); if(s!=Status::Ok) { return s; } }
      u32 b=r32(buffer+4*frame.next++); if(!b) { continue; }
      for(u32 k=0;k<=level;++k) { if(stack[k].b==b) { return Status::Corrupt; } }
      u32 depth=frame.depth; stack[++level]={b,depth-1,0}; continue;
    }
    if(count==~0u) { return Status::FileTooLarge; }
    ++count; if(!level) { break; } --level;
  }
  return Status::Ok;
}
Status detach(Transaction& tx,u8* in,u64 first,DiskJob& job) {
  struct Frame { u8* pointers; u32 depth,next,count; u64 base,span; } stack[4]{};
  u32 total=0; u64 n=tx.f.block_size/4,base=0;
  for(u32 root=0;root<15;++root) {
    u32 depth=root<12?0:root-11; u64 span=(u64)1<<((shift(tx.f)-2)*depth);
    u8* slot=in+40+4*root; u32 b=r32(slot);
    if(b && base+span>first) {
      if(base>=first) {
        if(job.count==job.capacity) { return Status::Corrupt; }
        job.roots[job.count++]={b,depth}; w32(slot,0);
      } else if(depth) {
        u8* p=tx.block(b,5-depth); if(!p) { return tx.status; }
        u32 level=0; stack[0]={p,depth-1,0,(u32)n,base,span>> (shift(tx.f)-2)};
        for(;;) {
          auto& frame=stack[level];
          if(frame.next==frame.count) { if(!level) { break; } --level; continue; }
          u32 i=frame.next++; u64 at=frame.base+(u64)i*frame.span;
          u8* childslot=frame.pointers+4*i; u32 child=r32(childslot);
          if(!child || at+frame.span<=first) { continue; }
          if(at>=first) {
            if(job.count==job.capacity) { return Status::Corrupt; }
            job.roots[job.count++]={child,frame.depth}; w32(childslot,0);
          } else if(frame.depth) {
            u32 d=frame.depth; u64 size=frame.span;
            p=tx.block(child,5-d); if(!p) { return tx.status; }
            stack[++level]={p,d-1,0,(u32)n,at,size>>(shift(tx.f)-2)};
          }
        }
      }
    }
    base+=span;
  }
  for(u32 i=0;i<job.count;++i) { Status s=count_tree(tx,job.roots[i],total); if(s!=Status::Ok) { return s; } }
  if(total>0x7fffffffu) { return Status::FileTooLarge; }
  return tx.account(in,-(i32)total);
}
}
WriteResult data(void* context,u64 key,u64 offset,const void* bytes,u32 count,WriteIntent intent,BackendCallContext&) {
  auto& f=*(Filesystem*)context; Transaction tx(f); u8* in=nullptr;
  if(count>IoMax || (count && !bytes)) { return {Status::Invalid,0,false}; }
  if(regular(tx,key,in,intent==WriteIntent::Append)!=Status::Ok) { return {tx.status,0,false}; }
  u64 old=length(in); if(intent==WriteIntent::Append) { offset=old; }
  if(offset>maximum_length(f.block_size) || count>maximum_length(f.block_size)-offset) { return {Status::FileTooLarge,0,false}; }
  if(!count) { return {Status::Ok,0,false}; }
  u32 now=0; tx.status=time_now(now); if(tx.status!=Status::Ok) { return {tx.status,0,false}; }
  if(offset>old) { zero_tail(tx,in,old); }
  u32 done=0;
  while(done<count && tx.status==Status::Ok) {
    u64 at=offset+done; u32 within=(u32)(at&(f.block_size-1)),n=f.block_size-within;
    if(n>count-done) { n=count-done; }
    u32 existing=tx.map(in,at>>shift(f),false);
    u32 b=existing?existing:tx.map(in,at>>shift(f),true); if(!b) { break; }
    u8* p=tx.block(b,0); if(!p) { break; }
    copy(p+within,(const u8*)bytes+done,n);
    for(auto* e=tx.edits;e;e=e->next) { if(e->block==b) { e->order=at; break; } }
    if(existing && at<old) { for(auto* e=tx.edits;e;e=e->next) { if(e->block==b) {
      e->confirm_at=done; e->confirm_offset=within; e->confirm_length=(u32)(old-at<n?old-at:n); break;
    } } }
    done+=n;
  }
  u64 size=offset+count>old?offset+count:old;
  if(tx.status==Status::Ok) { length(in,size); w32(in+12,now); w32(in+16,now); run(tx,size); }
  u32 confirmed=0;
  if(tx.status!=Status::Ok) { for(;;) {
    u32 before=confirmed;
    for(auto* e=tx.edits;e;e=e->next) { if(e->confirm_length && e->confirm_at==confirmed) {
      u32 n=e->written>e->confirm_offset?e->written-e->confirm_offset:0;
      if(n>e->confirm_length) { n=e->confirm_length; }
      confirmed+=n; break;
    } }
    if(confirmed==before) { break; }
  } }
  return {tx.status,tx.status==Status::Ok?count:confirmed,tx.effects};
}
MutationResult truncate(void* context,u64 key,u64 size,BackendCallContext& call) {
  auto& f=*(Filesystem*)context; Transaction tx(f); u8* in=nullptr;
  if(regular(tx,key,in)!=Status::Ok) { return {tx.status,false}; }
  if(size>maximum_length(f.block_size)) { return {Status::FileTooLarge,false}; }
  u64 old=length(in); if(size==old) { return {Status::Ok,false}; }
  u32 now=0; tx.status=time_now(now); if(tx.status!=Status::Ok) { return {tx.status,false}; }
  DiskJob* job=nullptr;
  if(size<old) {
    job=new_job(f,3*(f.block_size/4)+15); if(!job) { return {Status::NoMemory,false}; }
    tx.status=prepare_job(*job,key,call,now);
    if(tx.status==Status::Ok) { tx.status=detach(tx,in,(size+f.block_size-1)>>shift(f),*job); }
    if(tx.status==Status::Ok) { zero_tail(tx,in,size); }
  } else { zero_tail(tx,in,old); }
  if(tx.status==Status::Ok) { length(in,size); w32(in+12,now); w32(in+16,now); run(tx,size); }
  if(job && tx.effects && job->count) {
    // Even a failed disconnect keeps the pre-reserved roots. The quarantined
    // worker transfers them to repair storage without attempting another I/O.
    Status s=submit_job(*job,call.reclaim);
    if(s!=Status::Ok) { preserve_job(*job,s); }
    if(tx.status==Status::Ok) { tx.status=s; }
    job=nullptr;
  }
  // A failed transaction retains its complete before-published resource
  // images; the volume is quarantined and no allocator can reuse them.
  delete_job(job);
  return {tx.status,tx.effects};
}
}
