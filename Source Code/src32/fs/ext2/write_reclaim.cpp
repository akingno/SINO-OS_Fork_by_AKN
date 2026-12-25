#include "write_internal.h"
enum class Ext2JobStorage : u32 { Job };
void* operator new(decltype(sizeof(0)),void* p,Ext2JobStorage) noexcept { return p; }
namespace fs::ext2::write {
namespace {
// One bitmap and its counters are staged per batch. All referenced data was
// disconnected and flushed before entering this worker; freed bits are never
// exposed to the allocator until this batch releases the volume lock.
struct ReleaseBatch {
  DiskJob& job;
  u32 bitmap_block = 0, descriptor_block = 0;
  bool dirty = false;
  Status flush() {
    if(!dirty) { return Status::Ok; }
    auto& f=*job.fs; u8* bitmap=job.buffers+4*f.block_size;
    Status s=write_exact(f,(u64)bitmap_block*f.block_size,bitmap,f.block_size);
    if(s==Status::Ok) { s=write_exact(f,(u64)descriptor_block*f.block_size,bitmap+f.block_size,f.block_size); }
    if(s==Status::Ok) { s=write_exact(f,1024,bitmap+2*f.block_size,1024); }
    if(s==Status::Ok) { s=barrier(f); }
    dirty=false; return s;
  }
  Status release(u32 key,bool inode,mm::MaintenanceBudget& budget) {
    auto& j=job; auto& f=*j.fs;
    u32 index=inode?key-1:key-f.first;
    u32 per=inode?f.inodes_per_group:f.per_group,group=index/per,bit=index%per;
    if(group>=f.group_count || (!inode && !usable(f,key))) { return Status::Corrupt; }
    u32 b=inode?f.groups[group].inode_bitmap:f.groups[group].bitmap;
    u8* bitmap=j.buffers+4*f.block_size; u8* gd=bitmap+f.block_size; u8* sb=gd+f.block_size;
    if(b!=bitmap_block) {
      // Includes the fixed bitmap/GDT/SB I/O and flush for this bitmap batch.
      if(!budget.take(mm::MaintenanceWork::Reference,16)) { return Status::Again; }
      Status s=flush(); if(s!=Status::Ok) { return s; }
      bitmap_block=b; descriptor_block=f.first+1+(group*32>>shift(f));
      s=read_exact(f,(u64)b*f.block_size,bitmap,f.block_size);
      if(s==Status::Ok) { s=read_exact(f,(u64)descriptor_block*f.block_size,gd,f.block_size); }
      if(s==Status::Ok) { s=read_exact(f,1024,sb,1024); }
      if(s!=Status::Ok) { return s; }
    }
    if(!budget.take(mm::MaintenanceWork::Reference)) { return Status::Again; }
    u8* desc=gd+((group*32)&(f.block_size-1)); u32 field=inode?14:12,total=inode?16:12;
    if(!(bitmap[bit>>3]&(1u<<(bit&7))) || r16(desc+field)==65535 || r32(sb+total)==~0u ||
        (inode && j.directory && !r16(desc+16))) { return Status::Corrupt; }
    bitmap[bit>>3]&=~(1u<<(bit&7)); w16(desc+field,r16(desc+field)+1); w32(sb+total,r32(sb+total)+1);
    if(inode && j.directory) { w16(desc+16,r16(desc+16)-1); }
    dirty=true; return Status::Ok;
  }
};
ReclaimProgress step(void*,ReclaimJob& work,mm::MaintenanceBudget& budget) {
  auto& j=*reinterpret_cast<DiskJob*>(&work); auto& f=*j.fs; auto& runtime=*f.writer;
  Status s=guard(f); if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
  if(runtime.cache_owner!=&j) {
    runtime.cache_owner=&j; for(auto& key:runtime.cached) { key=0; }
  }
  ReleaseBatch batch{j};
  u32 needed=1;
  for(;;) {
    if(j.inode && !j.detached) {
      needed=16; if(!budget.take(mm::MaintenanceWork::Reference,needed)) { break; }
      u8* buffer=j.buffers+3*f.block_size;
      u64 at=inode_offset(f,j.inode),base=at&~(u64)(f.block_size-1);
      s=read_exact(f,base,buffer,f.block_size);
      if(s==Status::Ok) {
        u8* p=buffer+(u32)(at-base);
        if(r16(p+26)) { s=Status::Corrupt; }
        else {
          zero(p+40,60); length(p,0); w32(p+28,0); w32(p+104,0); w32(p+20,j.deletion_time);
          s=write_exact(f,base,buffer,f.block_size); if(s==Status::Ok) { s=barrier(f); }
        }
      }
      if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
      j.detached=true; continue;
    }
    if(!j.started && j.current<j.count) {
      auto r=j.roots[j.current]; j.stack[0]={r.block,r.depth,0}; j.level=0; j.started=true;
    }
    if(j.started) {
      auto& frame=j.stack[j.level];
      if(!usable(f,frame.block)) { return {ReclaimDisposition::Failed,Status::Corrupt}; }
      if(frame.depth && frame.index<f.block_size/4) {
        if(j.level>=3) { return {ReclaimDisposition::Failed,Status::Corrupt}; }
        u8* p=j.buffers+j.level*f.block_size;
        if(runtime.cached[j.level]!=frame.block) {
          needed=16; if(!budget.take(mm::MaintenanceWork::Reference,needed)) { break; }
          s=read_exact(f,(u64)frame.block*f.block_size,p,f.block_size);
          if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
          runtime.cached[j.level]=frame.block;
        }
        needed=1; if(!budget.take(mm::MaintenanceWork::Reference)) { break; }
        // At most 64 empty slots per unit, or one nonempty child transition.
        for(u32 skipped=0;skipped<64 && frame.index<f.block_size/4;++skipped) {
          u32 child=r32(p+4*frame.index++);
          if(child) {
            for(u32 k=0;k<=j.level;++k) { if(j.stack[k].block==child) { return {ReclaimDisposition::Failed,Status::Corrupt}; } }
            u32 depth=frame.depth; j.stack[++j.level]={child,depth-1,0}; break;
          }
        }
        continue;
      }
      s=batch.release(frame.block,false,budget);
      if(s==Status::Again) { needed=16; break; }
      if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
      if(j.level) { --j.level; } else { j.started=false; ++j.current; }
      continue;
    }
    if(j.acl) {
      needed=33; if(!budget.available(needed)) { break; }
      budget.take(mm::MaintenanceWork::Reference,16);
      u8* buffer=j.buffers+3*f.block_size;
      s=read_exact(f,(u64)j.acl*f.block_size,buffer,f.block_size);
      bool ignored=false; if(s==Status::Ok) { s=validate_attrs(f,buffer,ignored); }
      if(s==Status::Ok) {
        u32 refs=r32(buffer+4);
        if(refs==1) { s=batch.release(j.acl,false,budget); }
        else { w32(buffer+4,refs-1); s=write_exact(f,(u64)j.acl*f.block_size,buffer,f.block_size); if(s==Status::Ok) { s=barrier(f); } }
      }
      if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
      j.acl=0; continue;
    }
    if(j.inode) {
      s=batch.release(j.inode,true,budget);
      if(s==Status::Again) { needed=16; break; }
      if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
      j.inode=0;
    }
    s=batch.flush(); if(s!=Status::Ok) { return {ReclaimDisposition::Failed,s}; }
    if(j.accounted) { --runtime.session.reclaim_tasks; j.accounted=false; }
    return {ReclaimDisposition::Done,Status::Ok};
  }
  s=batch.flush();
  return s==Status::Ok?ReclaimProgress{ReclaimDisposition::More,Status::Ok,needed}:ReclaimProgress{ReclaimDisposition::Failed,s};
}
void failed_job(void*,ReclaimJob& work,Status s) {
  auto& j=*reinterpret_cast<DiskJob*>(&work); auto& r=*j.fs->writer;
  failed(r.session,s);
  if(j.accounted) { --r.session.reclaim_tasks; j.accounted=false; }
  ++r.session.repair_records; j.retained=true; j.next=r.failed_jobs; r.failed_jobs=&j;
}
void dispose(ReclaimJob& work) {
  auto* j=reinterpret_cast<DiskJob*>(&work); if(!j->retained) { delete_job(j); }
}
const ReclaimOps job_ops{step,failed_job,dispose,true};
}
DiskJob* new_job(Filesystem& f,u32 capacity) {
  u32 bytes=sizeof(DiskJob)+capacity*sizeof(TreeRoot);
  void* p=kmalloc(bytes); if(!p) { return nullptr; }
  auto* j=new(p,Ext2JobStorage::Job) DiskJob;
  j->fs=&f; j->capacity=capacity; j->roots=(TreeRoot*)(j+1); j->buffers=f.writer->scratch;
  return j;
}
void delete_job(DiskJob* j) { if(j) { if(j->fs->writer->cache_owner==j) { j->fs->writer->cache_owner=nullptr; } cancel_reclaim(j->work); j->~DiskJob(); kfree(j); } }
Status prepare_job(DiskJob& j,u64 key,BackendCallContext& call,u32 time) {
  j.deletion_time=time;
  if(j.work.state==ReclaimState::Prepared) { return Status::Ok; }
  return call.mount?prepare_reclaim(*call.mount,job_ops,nullptr,key,j.work):Status::Invalid;
}
Status submit_job(DiskJob& j,ReclaimSink& sink) {
  Status s=sink.submit(j.work);
  if(s==Status::Ok) { ++j.fs->writer->session.reclaim_tasks; j.accounted=true; }
  return s;
}
void preserve_job(DiskJob& j,Status error) { failed_job(nullptr,j.work,error); cancel_reclaim(j.work); }
Status pin(Filesystem& f,u64 key) {
  if(!f.writer) { return Status::Ok; }
  if(auto* p=find(f,key)) { if(p->pins==~0u) { return Status::Limit; } ++p->pins; return Status::Ok; }
  auto* p=(Live*)kzalloc(sizeof(Live)+f.inode_size); if(!p) { return Status::NoMemory; }
  p->raw=(u8*)(p+1); p->key=(u32)key; p->pins=1;
  Status s=copy_inode(f,key,p->raw,f.inode_size);
  if(s==Status::Ok) { p->job=new_job(f); if(!p->job) { s=Status::NoMemory; } }
  if(s!=Status::Ok) { delete_job(p->job); kfree(p); return s; }
  p->next=f.writer->live; f.writer->live=p; return Status::Ok;
}
void unpin(Filesystem& f,u64 key,ReclaimSink& sink) {
  Live** link=&f.writer->live; while(*link && (*link)->key!=key) { link=&(*link)->next; }
  if(!*link) { return; }
  auto* p=*link; if(--p->pins) { return; }
  *link=p->next;
  if(p->private_inode || p->unlinked) {
    auto* j=p->job; j->inode=p->key; j->directory=(r16(p->raw)&0xf000)==0x4000; j->acl=r32(p->raw+104);
    for(u32 i=0;i<15;++i) { u32 b=r32(p->raw+40+4*i); if(b) { j->roots[j->count++]={b,i<12?0:i-11}; } }
    if(p->private_inode) { --f.writer->session.private_inodes; } else { --f.writer->session.unlinked_pins; }
    Status s=submit_job(*j,sink);
    if(s!=Status::Ok) { failed_job(nullptr,j->work,s); cancel_reclaim(j->work); }
  } else { delete_job(p->job); }
  kfree(p);
}
void stop(Filesystem& f) {
  if(!f.writer) { return; }
  auto* r=f.writer;
  // The caller has unregistered the mount; no live pins or queued jobs remain.
  while(r->live) { auto* p=r->live; r->live=p->next; delete_job(p->job); kfree(p); }
  while(r->failed_jobs) { auto* j=r->failed_jobs; r->failed_jobs=j->next; delete_job(j); }
  free_edits(r->repairs); close(r->session); kfree(r->scratch); kfree(r); f.writer=nullptr;
}
}
