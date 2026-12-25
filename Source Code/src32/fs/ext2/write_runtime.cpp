#include "write_internal.h"
#include "../../rtc.h"
enum class Ext2Storage : u32 { Runtime };
void* operator new(decltype(sizeof(0)),void* p,Ext2Storage) noexcept { return p; }
namespace fs::ext2::write {
Status read_exact(Filesystem& f,u64 at,void* p,u32 n) {
  auto r=f.volume.read(at,p,n); return r.status!=Status::Ok?r.status:r.bytes==n?Status::Ok:Status::Io;
}
Status write_exact(Filesystem& f,u64 at,const void* p,u32 n) {
  auto r=f.volume.write(at,p,n);
  return r.status==Status::Ok && r.bytes==n?Status::Ok:failed(f.writer->session,r.status==Status::Ok?Status::Io:r.status);
}
Status barrier(Filesystem& f) { auto s=f.volume.flush(); return s==Status::Ok?s:failed(f.writer->session,s); }
u64 inode_offset(const Filesystem& f,u32 key) {
  --key; return (u64)f.groups[key/f.inodes_per_group].table*f.block_size+(u64)(key%f.inodes_per_group)*f.inode_size;
}
bool usable(const Filesystem& f,u32 b) {
  if(b<f.first || b>=f.blocks) { return false; }
  const Group& g=f.groups[(b-f.first)/f.per_group];
  return b>=g.reserved_end && b!=g.bitmap && b!=g.inode_bitmap &&
    !(b>=g.table && b-g.table<(f.inodes_per_group*f.inode_size>>shift(f)));
}
Live* find(Filesystem& f,u64 key) {
  for(Live* p=f.writer?f.writer->live:nullptr;p;p=p->next) { if(p->key==key) { return p; } }
  return nullptr;
}
Status time_now(u32& out) {
  RtcDateTime t{}; if(rtc_read(&t)!=0) { return Status::Again; }
  return calendar_seconds(t.year,t.month,t.day,t.hour,t.minute,t.second,out);
}
Status flags(const u8* p,bool adding,bool append) {
  u32 bits=r32(p+32);
  if(bits&0x10) { return Status::Denied; }
  if((bits&0x20) && !adding && !append) { return Status::Denied; }
  constexpr u32 supported=0x1|0x2|0x10|0x20|0x40|0x80|0x1000|0x8000|0x20000;
  if(bits&~supported) { return Status::NotSupported; }
  if((bits&0x1000) && (r16(p)&0xf000)!=0x4000) { return Status::NotSupported; }
  return Status::Ok;
}
void free_edits(Edit* e) { while(e) { auto* next=e->next; kfree(e); e=next; } }
Status start(Filesystem& f) {
  if(f.writer) { return Status::Invalid; }
  void* storage=kmalloc(sizeof(Runtime)); if(!storage) { return Status::NoMemory; }
  auto* r=new(storage,Ext2Storage::Runtime) Runtime;
  Status s=open(f,r->session);
  if(s==Status::Ok) { r->scratch=(u8*)kmalloc(7*f.block_size); if(!r->scratch) { s=Status::NoMemory; } }
  if(s!=Status::Ok) { close(r->session); kfree(r); return s; }
  f.writer=r; return Status::Ok;
}
Status guard(Filesystem& f) { return f.writer?access(f.writer->session):Status::Ok; }
Status copy_inode(Filesystem& f,u64 key,u8* out,u32 n) {
  Status s=guard(f); if(s!=Status::Ok) { return s; }
  if(!key || key>f.inodes || n>f.inode_size) { return Status::Corrupt; }
  if(auto* p=find(f,key)) { copy(out,p->raw,n); return Status::Ok; }
  return read_exact(f,inode_offset(f,(u32)key),out,n);
}
bool held_unlinked(Filesystem& f,u64 key) { auto* p=find(f,key); return p && (p->private_inode || p->unlinked); }
Transaction::Transaction(Filesystem& fs):f(fs) {
  status=f.writer?guard(f):Status::ReadOnly;
  if(f.writer) { f.writer->cache_owner=nullptr; }
  if(status==Status::Ok) { scratch=(u8*)kmalloc(f.block_size); if(!scratch) { status=Status::NoMemory; } }
}
Transaction::~Transaction() {
  if(effects && status!=Status::Ok) {
    failed(f.writer->session,status);
    if(edits) { Edit* tail=edits; while(tail->next) { tail=tail->next; } tail->next=f.writer->repairs; f.writer->repairs=edits; edits=nullptr; ++f.writer->session.repair_records; }
  }
  free_edits(edits); free_edits(snapshots); kfree(scratch);
}
Status Transaction::read(u32 b,void* p) {
  for(auto* e=edits;e;e=e->next) { if(e->block==b) { copy(p,e->bytes,f.block_size); return Status::Ok; } }
  return read_exact(f,(u64)b*f.block_size,p,f.block_size);
}
u8* Transaction::block(u32 b,u32 phase,bool blank) {
  if(status!=Status::Ok) { return nullptr; }
  if(b>=f.blocks) { status=Status::Corrupt; return nullptr; }
  for(auto* e=edits;e;e=e->next) { if(e->block==b) {
    // New indirect blocks are initialized before their allocation is published.
    if(e->phase!=0 && phase>e->phase) { e->phase=phase; }
    return e->bytes;
  } }
  if(effects) { status=Status::Corrupt; return nullptr; }
  auto* e=(Edit*)kmalloc(sizeof(Edit)+f.block_size);
  if(!e) { status=Status::NoMemory; return nullptr; }
  e->bytes=(u8*)(e+1); e->block=b; e->phase=phase;
  e->confirm_at=e->confirm_offset=e->confirm_length=e->written=0; e->order=~0ull;
  if(blank) { zero(e->bytes,f.block_size); }
  else { status=read_exact(f,(u64)b*f.block_size,e->bytes,f.block_size); if(status!=Status::Ok) { kfree(e); return nullptr; } }
  e->next=edits; edits=e; return e->bytes;
}
u8* Transaction::inode(u32 key,u32 phase) {
  if(!key || key>f.inodes) { status=Status::Corrupt; return nullptr; }
  u64 at=inode_offset(f,key); u8* b=block((u32)(at>>shift(f)),phase);
  return b?b+(u32)(at&(f.block_size-1)):nullptr;
}
u32 Transaction::allocate(bool ino,bool directory) {
  if(status!=Status::Ok) { return 0; }
  u32& cursor=ino?f.writer->inode_group:f.writer->block_group;
  const u32 start=cursor;
  for(u32 turn=0;turn<f.group_count;++turn) {
    const u32 g=(start+turn)%f.group_count;
    u32 bitmap=ino?f.groups[g].inode_bitmap:f.groups[g].bitmap;
    status=read(bitmap,scratch); if(status!=Status::Ok) { return 0; }
    u32 count=ino?f.inodes_per_group:f.per_group;
    u64 base=ino?(u64)g*count+1:(u64)g*count+f.first;
    u64 end=ino?(u64)f.inodes+1:f.blocks; if(base+count>end) { count=(u32)(end-base); }
    for(u32 i=0;i<count;++i) {
      u32 key=(u32)base+i;
      if((scratch[i>>3]&(1u<<(i&7))) || (ino?key<f.first_inode:!usable(f,key))) { continue; }
      u8* bm=block(bitmap,1);
      u32 descriptor=(f.first+1)+(g*32>>shift(f));
      u8* gd=block(descriptor,1); u8* sb=block(1024>>shift(f),1);
      if(status!=Status::Ok) { return 0; }
      gd+=(g*32)&(f.block_size-1); sb+=1024&(f.block_size-1);
      u32 field=ino?14:12, total=ino?16:12;
      if(!r16(gd+field) || !r32(sb+total) || (directory && r16(gd+16)==65535)) { status=Status::Corrupt; return 0; }
      bm[i>>3]|=1u<<(i&7); w16(gd+field,r16(gd+field)-1); w32(sb+total,r32(sb+total)-1);
      if(directory) { w16(gd+16,r16(gd+16)+1); }
      w16(sb+58,r16(sb+58)&~1u);
      cursor=g; return key;
    }
  }
  status=Status::NoSpace; return 0;
}
Status Transaction::account(u8* in,i32 blocks) {
  long long sectors=(long long)r32(in+28)+(long long)blocks*(f.block_size/512);
  if(sectors<0 || sectors>0xffffffffll) { return status=Status::FileTooLarge; }
  w32(in+28,(u32)sectors); return Status::Ok;
}
u32 Transaction::map(u8* in,u64 logical,bool make) {
  if(status!=Status::Ok) { return 0; }
  u32 depth=0,index=0; u64 n=f.block_size/4,span=n;
  if(logical<12) { index=(u32)logical; }
  else {
    logical-=12;
    for(depth=1;depth<=3;++depth) { if(logical<span) { break; } logical-=span; span*=n; }
    if(depth>3) { status=Status::FileTooLarge; return 0; }
    index=11+depth;
  }
  u8* slot=in+40+index*4;
  for(u32 level=depth;;--level) {
    u32 b=r32(slot);
    if(!b && make) {
      b=allocate(); if(!b) { return 0; }
      if(!block(b,0,true) || account(in,1)!=Status::Ok) { return 0; }
      w32(slot,b);
    }
    if(!b) { return 0; }
    if(!usable(f,b)) { status=Status::Corrupt; return 0; }
    if(!level) { return b; }
    // Editing the bounded path retains only blocks touched by this request.
    u8* p=nullptr;
    if(make) { p=block(b,5-level); }
    else { status=read(b,scratch); if(status==Status::Ok) { p=scratch; } }
    if(!p) { return 0; }
    u32 bits=(shift(f)-2)*(level-1);
    index=(u32)(logical>>bits); logical&=((u64)1<<bits)-1;
    slot=p+index*4;
  }
}
Status Transaction::begin() {
  if(status!=Status::Ok) { return status; }
  effects=true; return status=dirty(f,f.writer->session);
}
Status Transaction::checkpoint(u32 b,u32 phase) {
  if(status!=Status::Ok) { return status; }
  for(auto* e=snapshots;e;e=e->next) { if(e->block==b && e->phase==phase) { return status=read(b,e->bytes); } }
  auto* e=(Edit*)kmalloc(sizeof(Edit)+f.block_size);
  if(!e) { return status=Status::NoMemory; }
  e->bytes=(u8*)(e+1); e->block=b; e->phase=phase;
  e->confirm_at=e->confirm_offset=e->confirm_length=e->written=0; e->order=~0ull;
  status=read(b,e->bytes); if(status!=Status::Ok) { kfree(e); return status; }
  e->next=snapshots; snapshots=e; return status;
}
Status Transaction::flush_phase(u32 phase) {
  if(status!=Status::Ok) { return status; }
  // Order data edits by logical file position, including fragmented files.
  if(phase==0) {
    Edit* ordered=nullptr;
    while(edits) {
      Edit* e=edits; edits=e->next; Edit** at=&ordered;
      while(*at && (*at)->order<=e->order) { at=&(*at)->next; }
      e->next=*at; *at=e;
    }
    edits=ordered;
  }
  bool any=false;
  for(u32 list=0;list<2;++list) { for(auto* e=list?edits:snapshots;e;e=e->next) { if(e->phase==phase) {
    if(phase==6) {
      // The name and any split record tail precede the sector containing
      // its inode/visibility field. A sector write may fail, never a block
      // atomicity assumption. Unmodified sectors retain their exact bytes.
      for(u32 left=f.block_size;left && status==Status::Ok;left-=512) {
        status=write_exact(f,(u64)e->block*f.block_size+left-512,e->bytes+left-512,512);
        // A completed WRITE may still be in the device cache. Make each tail
        // durable before a preceding sector can expose its record/name bytes.
        if(status==Status::Ok && left>512) { status=barrier(f); }
      }
    } else {
      auto result=f.volume.write((u64)e->block*f.block_size,e->bytes,f.block_size);
      e->written=result.bytes;
      if(result.status!=Status::Ok || result.bytes!=f.block_size)
        { status=failed(f.writer->session,result.status==Status::Ok?Status::Io:result.status); }
    }
    if(status!=Status::Ok) { return status; }
    any=true;
  } } }
  if(any) { status=barrier(f); }
  return status;
}
void Transaction::refresh() {
  for(auto* p=f.writer->live;p;p=p->next) {
    u64 at=inode_offset(f,p->key);
    for(auto* e=edits;e;e=e->next) { if(e->block==(at>>shift(f))) { copy(p->raw,e->bytes+(u32)(at&(f.block_size-1)),f.inode_size); break; } }
  }
}
}
