#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <fstream>
#include <iterator>
#include <set>
#include <map>
#include <algorithm>
#include "../../../../src32/rtc.h"
#include "../../../../src32/disk.h"
#include "../../../../src32/fs/ext2/ext2.h"
#include "../../../../src32/vfs/directory.h"
#include "../../../../src32/vfs/internal.h"
#include "../../../../src32/fs/memory_device.h"
#include "../../../../src32/boot-layout.h"
using namespace vfs;
namespace ext=fs::ext2;
static u32 allocations=0,writes=0,flushes=0;
extern "C" int rtc_read(RtcDateTime* p) {*p={2026,12,25,12,0,0};return 0;}
extern "C" void* kmalloc(u32 n) {void* p=std::malloc(n);if(p)++allocations;return p;}
extern "C" void* kzalloc(u32 n) {void* p=kmalloc(n);if(p)std::memset(p,0,n);return p;}
extern "C" void kfree(void* p) {if(p){assert(allocations);--allocations;std::free(p);}}
Disk disks[4];
u32 disk_read(int, u64, u32,u8*) {assert(false);return 0;}
u32 disk_write(int, u64, u32,const u8*) {++writes;return 0;}
int disk_flush(int) {++flushes;return 0;}
static void expect(Status a,Status b,int line) {if(a!=b){std::fprintf(stderr,"line %d status %d expected %d\n",line,(int)a,(int)b);std::abort();}}
#define EQ(a,b) expect((a),(b),__LINE__)
#define OK(a) EQ(a,Status::Ok)
static u32 le(const u8* p) {return p[0]|(u32)p[1]<<8|(u32)p[2]<<16|(u32)p[3]<<24;}
struct Media {std::vector<u8> bytes;};
static Media load(const std::string& dir,const char* name) {std::ifstream in(dir+"/"+name,std::ios::binary);assert(in.good());Media m;m.bytes.assign(std::istreambuf_iterator<char>(in),{});return m;}
static void named_node(const MountRef& mount,const std::string& name,NodeRef& out) {
  OK(vfs::root(mount,out));size_t at=0;
  while(at<name.size()){auto end=name.find('/',at);if(end==std::string::npos)end=name.size();NodeRef next;OK(vfs::lookup(out,{name.data()+at,(u32)(end-at)},next));release(out);OK(retain(next,out));release(next);at=end+1;}
}
static void check_image(const std::string& dir,const char* name,bool boot) {
  Media medium=load(dir,(std::string(name)+".img").c_str());
  if(boot) { std::vector<u8> full(BOOT_SECTORS*512,0xa5);std::copy(medium.bytes.begin(),medium.bytes.end(),full.begin()+BOOT_SYSTEM_START_SECTOR*512);medium.bytes.swap(full); }
  const auto original=medium.bytes;
  fs::block::MemoryDevice memory;fs::block::Device device;OK(memory.initialize(medium.bytes.data(),(u32)medium.bytes.size(),42,device));
  fs::block::Volume volume;
  if(boot) { OK(fs::block::boot_system_volume(device,volume)); }
  else { OK(fs::block::Volume::create(device,0,device.sectors,false,fs::block::VolumePurpose::Filesystem,volume)); }
  u8 sector[512]{};EQ(volume.write(0,sector,512).status,Status::ReadOnly);EQ(volume.flush(),Status::ReadOnly);
  ext::Filesystem f;OK(ext::open(volume,f));auto uuid=load(dir,(std::string(name)+".uuid").c_str());assert(uuid.bytes.size()==16&&!std::memcmp(f.uuid.bytes,uuid.bytes.data(),16));MountRef mount;OK(register_backend(ext::operations(),&f,true,mount));
  std::ifstream manifestFile(dir+"/"+name+".nul",std::ios::binary);assert(manifestFile.good());
  std::map<std::string,std::string> rows;std::map<std::string,u32> modes;std::string filename,source,mode;
  while(std::getline(manifestFile,filename,'\0')) { assert(bool(std::getline(manifestFile,source,'\0')));assert(bool(std::getline(manifestFile,mode,'\0')));modes[filename]=(u32)std::stoul(mode);assert(rows.emplace(filename,source).second); }
  for(const auto& row:rows) {
    NodeRef node;named_node(mount,row.first,node);BackendStat st{};OK(ext::operations().stat(&f,detail::Access::get(node)->key,st));assert(st.mode==modes[row.first]);
    if(row.first=="lost+found") {assert(st.size==12288&&st.allocated_bytes==12288&&st.mode==0700);}
    if(row.second.empty()) {
      assert(st.kind==NodeKind::Directory);std::set<std::string> wanted,actual;
      for(const auto& child:rows) { if(child.first.empty())continue;auto split=child.first.rfind('/');if((split==std::string::npos?"":child.first.substr(0,split))==row.first)wanted.insert(split==std::string::npos?child.first:child.first.substr(split+1)); }
      u8 buffer[288];u64 cookie=0;DirectoryProgress p{};
      do {OK(read_directory(node,cookie,buffer,sizeof(buffer),p));assert(p.done||p.cursor>cookie);cookie=p.cursor;for(u32 at=0;at<p.used;at+=le(buffer+at+16)){u32 length=buffer[at+20]|(u32)buffer[at+21]<<8;assert(actual.emplace((const char*)buffer+at+24,length).second);}}while(!p.done);
      assert(actual==wanted);
    } else {
      auto expected=load(dir,row.second.c_str());assert(st.kind==NodeKind::Regular&&st.size==expected.bytes.size());u64 offset=0;u8 buffer[65536];
      while(offset<st.size) {auto r=vfs::read_at(node,offset,buffer,sizeof(buffer));OK(r.status);assert(r.bytes&&r.bytes<=st.size-offset);assert(!std::memcmp(buffer,expected.bytes.data()+offset,r.bytes));offset+=r.bytes;}
      auto eof=vfs::read_at(node,offset,buffer,1);OK(eof.status);assert(!eof.bytes);
    }
    release(node);
  }
  OK(unregister_backend(mount));ext::close(f);assert(original==medium.bytes);
  assert(!allocations&&!ext2_temporary_buffers&&!ext2_inode_pins&&!vfs_live_nodes&&!vfs_mount_references&&!writes&&!flushes);
}
int main(int argc,char** argv) {
  assert(argc==2);std::string dir=argv[1];
  fs::block::MemoryDevice memory;fs::block::Device device;std::vector<u8> bytes(BOOT_SECTORS*512);for(u32 i=0;i<bytes.size();++i)bytes[i]=(u8)i;
  EQ(memory.initialize(nullptr,512,1,device),Status::Invalid);EQ(memory.initialize(bytes.data(),513,1,device),Status::Invalid);EQ(memory.initialize(bytes.data(),512,0,device),Status::Invalid);
  EQ(memory.initialize(reinterpret_cast<const void*>(~(__UINTPTR_TYPE__)0-255),512,1,device),Status::Invalid);assert(!device.identity);
  OK(memory.initialize(bytes.data(),(u32)bytes.size(),7,device));EQ(memory.initialize(bytes.data(),512,8,device),Status::Invalid);assert(device.identity==7&&device.readonly);
  fs::block::Volume volume;OK(fs::block::boot_system_volume(device,volume));u8 out[1024];auto r=volume.read(511,out,1024);OK(r.status);assert(r.bytes==1024&&!std::memcmp(out,bytes.data()+BOOT_SYSTEM_START_SECTOR*512+511,1024));
  EQ(volume.read(BOOT_SYSTEM_SECTORS*512-1,out,2).status,Status::Invalid);EQ(device.ops.read(device.context,device.sectors,1,out).status,Status::Invalid);
  EQ(volume.write(0,out,512).status,Status::ReadOnly);EQ(volume.flush(),Status::ReadOnly);auto bad=device;--bad.sectors;EQ(fs::block::boot_system_volume(bad,volume),Status::Invalid);
  bad=device;bad.readonly=false;EQ(fs::block::boot_system_volume(bad,volume),Status::Invalid);
  std::puts("PASS ext2.image.memory");
  check_image(dir,"system",true);std::puts("PASS ext2.image.system");
  check_image(dir,"data",false);std::puts("PASS ext2.image.data");
  check_image(dir,"large",false);std::puts("PASS ext2.image.large");
  return 0;
}
