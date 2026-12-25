#include "write_internal.h"
namespace fs::ext2::write {
Status validate_attrs(Filesystem& f,const u8* p,bool& default_acl) {
  default_acl=false;
  if(r32(p)!=0xea020000 || !r32(p+4) || r32(p+4)>1024 || r32(p+8)!=1) { return Status::Corrupt; }
  for(u32 i=16;i<32;i+=4) { if(r32(p+i)) { return Status::NotSupported; } }
  u32 end=32,first_value=f.block_size;
  while(end+4<=f.block_size && r32(p+end)) {
    if(end+16>f.block_size) { return Status::Corrupt; }
    u32 record=(16+p[end]+3)&~3u,offset=r16(p+end+2),size=r32(p+end+8);
    if(record>f.block_size-end || r32(p+end+4)) { return Status::Corrupt; }
    if(size && ((offset&3) || offset>f.block_size || size>f.block_size-offset)) { return Status::Corrupt; }
    for(u32 i=0;i<p[end];++i) { if(!p[end+16+i]) { return Status::Corrupt; } }
    if(size) {
      if(offset<first_value) { first_value=offset; }
      for(u32 prior=32;prior<end;prior+=(16+p[prior]+3)&~3u) {
        u32 off=r16(p+prior+2),n=r32(p+prior+8);
        if(n && offset<off+n && off<offset+size) { return Status::Corrupt; }
      }
    }
    if(p[end+1]==3) { default_acl=true; }
    end+=record;
  }
  return end+4<=first_value?Status::Ok:Status::Corrupt;
}
Status inline_attrs(const Filesystem& f,const u8* p) {
  if(f.inode_size==128) { return Status::Ok; }
  u32 extra=r16(p+128);
  if(extra>f.inode_size-128 || (extra&3)) { return Status::NotSupported; }
  u32 at=128+extra;
  if(at+4<=f.inode_size && r32(p+at)==0xea020000) { return Status::NotSupported; }
  return Status::Ok;
}
Status parent_attrs(Filesystem& f,const u8* p) {
  Status s=inline_attrs(f,p); if(s!=Status::Ok) { return s; }
  u32 b=r32(p+104); if(!b) { return Status::Ok; }
  if(!usable(f,b)) { return Status::Corrupt; }
  u8* buffer=(u8*)kmalloc(f.block_size); if(!buffer) { return Status::NoMemory; }
  s=read_exact(f,(u64)b*f.block_size,buffer,f.block_size);
  bool def=false; if(s==Status::Ok) { s=validate_attrs(f,buffer,def); }
  kfree(buffer); return s==Status::Ok && def?Status::NotSupported:s;
}
namespace {
Status sync_features(Filesystem& f) {
  auto& r=*f.writer; u8* primary=r.scratch; u8* other=primary+f.block_size;
  Status s=read_exact(f,1024,primary,1024); if(s!=Status::Ok) { return failed(r.session,s); }
  for(u32 g=1;g<f.group_count;++g) { if(backup_group(f,g)) {
    u64 at=((u64)f.first+(u64)g*f.per_group)*f.block_size;
    s=read_exact(f,at,other,1024); if(s!=Status::Ok) { return failed(r.session,s); }
    // Update negotiated revision/features only. Preserve counts, state, UUID,
    // backup group identity and every unrelated byte in each copy.
    const u32 fields[]={76,84,100};
    for(u32 off:fields) { copy(other+off,primary+off,4); }
    copy(other+88,primary+88,2);
    s=write_exact(f,at,other,1024); if(s!=Status::Ok) { return s; }
  } }
  return barrier(f);
}
}
Status upgrade_large(Filesystem& f,u64 size) {
  if(size<=0x7fffffffull || (f.ro_compat&2)) { return Status::Ok; }
  auto& r=*f.writer; u8* p=r.scratch;
  Status s=read_exact(f,1024,p,1024); if(s!=Status::Ok) { return failed(r.session,s); }
  w32(p+100,r32(p+100)|2); w32(p+76,1); w32(p+84,f.first_inode); w16(p+88,f.inode_size);
  s=write_exact(f,1024,p,1024); if(s!=Status::Ok) { return s; }
  f.ro_compat|=2; f.revision=1;
  return sync_features(f);
}
CommitResult volume_commit(void* context) {
  auto& f=*(Filesystem*)context; if(!f.writer) { return {Status::ReadOnly,0}; }
  Status s=guard(f); if(s!=Status::Ok) { return {s,0}; }
  return commit(f,f.writer->session);
}
}
