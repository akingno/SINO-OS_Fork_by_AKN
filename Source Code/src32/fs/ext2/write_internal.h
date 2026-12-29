#ifndef PAVONIS_EXT2_WRITE_INTERNAL_H
#define PAVONIS_EXT2_WRITE_INTERNAL_H
#include "write.h"
#include "../../mm/kmalloc.h"
namespace fs::ext2::write {
inline u16 r16(const u8* p) { return p[0] | (u16)p[1] << 8; }
inline u32 r32(const u8* p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
inline void w16(u8* p, u32 v) { p[0]=(u8)v; p[1]=(u8)(v>>8); }
inline void w32(u8* p, u32 v) { w16(p,v); w16(p+2,v>>16); }
inline void copy(void* dst, const void* src, u32 n) { auto* d=(u8*)dst; auto* s=(const u8*)src; while(n--) { *d++=*s++; } }
inline void zero(void* dst,u32 n) { auto* d=(u8*)dst; while(n--) { *d++=0; } }
inline u32 shift(const Filesystem& f) { return f.block_size==1024?10:f.block_size==2048?11:12; }
inline u64 length(const u8* p) { return r32(p+4) | ((r16(p)&0xf000)==0x8000 ? (u64)r32(p+108)<<32 : 0); }
inline void length(u8* p,u64 v) { w32(p+4,(u32)v); if((r16(p)&0xf000)==0x8000) { w32(p+108,(u32)(v>>32)); } }
struct Edit {
  Edit* next; u32 block, phase; u8* bytes;
  u32 confirm_at,confirm_offset,confirm_length,written;
  u64 order;
};
struct TreeRoot { u32 block,depth; };
struct DiskJob {
  ReclaimJob work;
  DiskJob* next = nullptr;
  Filesystem* fs = nullptr;
  TreeRoot* roots = nullptr;
  u32 capacity = 0,count = 0,current = 0,level = 0;
  struct Frame { u32 block,depth,index; } stack[4]{};
  u8* buffers = nullptr;
  u32 inode = 0,acl = 0,deletion_time = 0;
  bool directory = false,detached = false,started = false,retained = false,accounted = false;
};
struct Live { Live* next; u32 key,pins; u8* raw; DiskJob* job; bool private_inode,unlinked; };
struct Runtime {
  Session session;
  Live* live = nullptr;
  Edit* repairs = nullptr;
  DiskJob* failed_jobs = nullptr;
  u8* scratch = nullptr;
  u32 block_group = 0, inode_group = 0;
  DiskJob* cache_owner = nullptr;
  u32 cached[3]{};
};
Status read_exact(Filesystem&,u64,void*,u32);
Status write_exact(Filesystem&,u64,const void*,u32);
Status barrier(Filesystem&);
u64 inode_offset(const Filesystem&,u32);
bool usable(const Filesystem&,u32);
Live* find(Filesystem&,u64);
Status time_now(u32&);
Status flags(const u8*,bool adding=false,bool append=false);
void free_edits(Edit*);
DiskJob* new_job(Filesystem&,u32 capacity=15);
void delete_job(DiskJob*);
Status prepare_job(DiskJob&,u64,BackendCallContext&,u32 time);
Status submit_job(DiskJob&,ReclaimSink&);
void preserve_job(DiskJob&,Status);
Status validate_attrs(Filesystem&,const u8*,bool& default_acl);
Status inline_attrs(const Filesystem&,const u8*);
Status parent_attrs(Filesystem&,const u8*);
Status upgrade_large(Filesystem&,u64);
// All edits and resource reservations are prepared before begin(). An edit is
// a complete block image, including bytes outside the changed field.
struct Transaction {
  Filesystem& f;
  Edit* edits = nullptr;
  Edit* snapshots = nullptr;
  Status status = Status::Ok;
  bool effects = false;
  u8* scratch = nullptr;
  explicit Transaction(Filesystem&);
  ~Transaction();
  u8* block(u32,u32 phase,bool blank=false);
  u8* inode(u32,u32 phase=5);
  Status read(u32,void*);
  u32 allocate(bool inode=false,bool directory=false);
  Status account(u8*,i32 blocks);
  u32 map(u8*,u64,bool allocate);
  Status begin();
  Status checkpoint(u32 block,u32 phase);
  Status flush_phase(u32);
  void refresh();
};
}
#endif
