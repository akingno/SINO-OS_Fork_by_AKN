#ifndef SINO_TASK_EXECUTABLE_H
#define SINO_TASK_EXECUTABLE_H
#include "../vfs/vfs.h"
#include "../fs/ext2/startup.h"
#include "../mm/kmalloc.h"
#include "../lib/kstring.h"
namespace task {
// One load owns one reference and one page of staging memory. No kmap slot is
// held across filesystem I/O; another sleeping creator cannot overwrite it.
class ExecutableSource {
  vfs::NodeRef file_;
  vfs::NodeStat version_{};
public:
  u8* buffer=nullptr;
  ~ExecutableSource(){kfree(buffer);vfs::release(file_);}
  int open(const char* path,const vfs::NodeRef* captured) {
    vfs::Status s;
    if(captured&&captured->valid()){s=vfs::retain(*captured,file_);}
    else {
      vfs::PathRef resolved;s=vfs::resolve(vfs::ResolveMode::KernelAbsolute,nullptr,{path,strlen(path)},resolved);
      if(s==vfs::Status::Ok){s=vfs::retain(resolved.node,file_);}vfs::release(resolved);
    }
    // Only a direct kernel launch in the private test build may run a data
    // image. A user-created child always supplies a captured file.
#ifdef SINO_SHELL_BRIDGE
    if (captured && captured->valid())
#endif
    {
      if (s==vfs::Status::Ok) s=vfs::executable_status(file_);
    }
    if(s==vfs::Status::Ok){s=vfs::stat(file_,version_);}
    if(s!=vfs::Status::Ok){return (int)s;}
    if(version_.kind!=vfs::NodeKind::Regular||version_.size<sizeof(NativeHeader)||version_.size>SNX_V2_IMAGE_BYTES){return S_INVALID;}
    buffer=(u8*)kmalloc(4096);return buffer?S_OK:S_NOMEM;
  }
  u32 size()const{return (u32)version_.size;}
  bool packaged()const{return fs::ext2::system_node(version_);}
  bool trusted(const char* path)const{return fs::ext2::trusted_program(version_,path);}
  __attribute__((noinline)) int unchanged() const {
    vfs::NodeStat now{}; auto s=vfs::stat(file_,now);
    if(s!=vfs::Status::Ok){return (int)s;}
    return now.change==version_.change&&now.size==version_.size?S_OK:S_CHANGED;
  }
  int read(u64 offset,void* out,u32 bytes) {
    u32 done=0;
    while(done<bytes){
      int s=unchanged();if(s!=S_OK){return s;}
      auto r=vfs::read_at(file_,offset+done,(u8*)out+done,bytes-done);
      if(!r.bytes){return r.status==vfs::Status::Ok?S_IO:(int)r.status;}done+=r.bytes;
    }
    return unchanged();
  }
};
}
#endif
