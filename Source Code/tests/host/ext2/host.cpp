#include "../sector-fixture.h"
#include "../../../src32/rtc.h"
extern "C" int rtc_read(RtcDateTime* p) { *p={2026,12,25,12,0,0}; return 0; }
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
#include "../../../src32/fs/ext2/mount.h"
#include "../../../src32/vfs/directory.h"
#include "../../../src32/vfs/internal.h"
#include "../../../src32/disk.h"
using namespace vfs;
namespace ext = fs::ext2;
static u32 allocations = 0, writes = 0, flushes = 0;
static int fail_alloc = -1;
extern "C" void* kmalloc(u32 n) {
  if (fail_alloc == 0) { return nullptr; } if (fail_alloc > 0) { --fail_alloc; }
  void* p = std::malloc(n); if (p) { ++allocations; } return p;
}
extern "C" void* kzalloc(u32 n) { void* p = kmalloc(n); if (p) { std::memset(p, 0, n); } return p; }
extern "C" void kfree(void* p) { if (p) { assert(allocations); --allocations; std::free(p); } }
Disk disks[4];
u32 disk_read(int, u64, u32, u8*) { return 0; }
u32 disk_write(int, u64, u32, const u8*) { ++writes; return 0; }
int disk_flush(int) { ++flushes; return 0; }
struct Media {
  std::vector<u8> bytes; std::map<u64,std::vector<u8>> segments; u64 capacity=0;
  u64 fail = ~0ull, fail_at = ~0ull; u32 reads = 0, fail_nth=0; std::map<u32,u32> hits;
  u64 size() const {return capacity?capacity:bytes.size();}
  static Status read(void* p, u64 lba, u8* data) {
    auto& m = *static_cast<Media*>(p); ++m.reads; ++m.hits[lba];
    if(m.fail_nth&&m.reads==m.fail_nth)return Status::Io;
    if ((u64)lba * 512 >= m.fail || lba == m.fail_at) { return Status::Io; }
    assert((u64)lba * 512 + 512 <= m.size());
    if(m.capacity){std::memset(data,0,512);u64 offset=(u64)lba*512;auto it=m.segments.upper_bound(offset);if(it!=m.segments.begin()){--it;if(offset>=it->first&&offset+512<=it->first+it->second.size())std::memcpy(data,it->second.data()+offset-it->first,512);}}
    else std::memcpy(data, m.bytes.data() + (u64)lba * 512, 512); return Status::Ok;
  }
  static Status write(void*, u32, const u8*) { ++writes; return Status::Io; }
  static Status flush(void*) { ++flushes; return Status::Io; }
  // Record the original request before the fixture splits it for fault injection.
  bool trace = false;
  std::vector<std::pair<u64,u32>> requests;
  fs::block::Device device(u64 identity=1) {
    auto ops = fs::block::test_ops<read, write, flush>();
    ops.read = [](void* p,u64 first,u32 count,u8* data) {
      auto& m = *static_cast<Media*>(p);
      if (m.trace) m.requests.emplace_back(first,count);
      return fs::block::test_ops<read, write, flush>().read(p,first,count,data);
    };
    return {identity, size()/512, 512, false, this, ops};
  }
};
static void expect(Status a, Status b, int line) {
  if (a != b) { std::fprintf(stderr, "line %d status %d expected %d\n", line, (int)a, (int)b); std::abort(); }
}
#define EQ(a,b) expect((a),(b),__LINE__)
#define OK(a) EQ(a,Status::Ok)
static u32 le(const u8* p) { return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24; }
static void put(u8* p,u32 n) { for(u32 i=0;i<4;++i) p[i]=(u8)(n>>(8*i)); }
static fs::block::Volume view(Media& m) {
  fs::block::Volume v; OK(fs::block::Volume::create(m.device(),0,m.size()/512,true,fs::block::VolumePurpose::Filesystem,v)); return v;
}
static Media load(const std::string& dir,const char* name) {
  std::ifstream in(dir+"/"+name,std::ios::binary); assert(in.good());
  Media m; m.bytes.assign(std::istreambuf_iterator<char>(in),{}); return m;
}
static void pass(const char* id) { assert(!allocations && !ext2_temporary_buffers && !ext2_inode_pins && !writes && !flushes && !vfs_live_nodes && !vfs_mount_references && !vfs_open_states && !vfs_volume_claims); std::printf("PASS ext2.host.%s\n", id); }
static u64 lookup(ext::Filesystem& f,const char* name) { u64 k=0; OK(ext::operations().lookup(&f,2,{name,(u32)std::strlen(name)},k));return k; }
static u8* inode_bytes(Media& m,ext::Filesystem& f,u64 k) {
  u32 i=(u32)k-1;return m.bytes.data()+(u64)f.groups[i/f.inodes_per_group].table*f.block_size+(i%f.inodes_per_group)*f.inode_size;
}
static std::string directory,group,only;
static const std::set<std::string> reading={"block-1k","block-2k","block-4k","revision-zero","inode-stride","shared-xattr","sparse-1k","sparse-2k","sparse-4k","indexed-directory","metadata-special","partition-view","plain","read-counts","large-volume","child-mount"};
static bool enabled(const char* id){return (only.empty()||only==id)&&((group=="read")==bool(reading.count(id)));}
#include "tree-check.h"
static void geometry(Media& m,u32 size,u32 stride,const char* id) {
  ext::Filesystem f; OK(ext::open(view(m),f)); assert(f.block_size==size&&f.inode_size==stride);
  if(f.revision) assert(f.group_count>1);
  volume::ProbeInfo info;OK(ext::inspect(nullptr,view(m),info));assert(info.has_uuid==(f.revision!=0));
  auto k=lookup(f,"hello");char text[64]{};auto r=ext::operations().read_at(&f,k,0,text,sizeof(text));OK(r.status);assert(r.bytes==15&&!std::memcmp(text,"PAVO real ext2\n",15));
  if(!f.revision) {
    MountRef mount;NodeRef root;OK(register_backend(ext::operations(),&f,true,mount));OK(vfs::root(mount,root));
    u8 page[280];DirectoryProgress p{};u64 cursor=0;bool found=false;
    do {OK(read_directory(root,cursor,page,sizeof(page),p));for(u32 at=0;at<p.used;at+=le(page+at+16)){assert(page[at+22]==0);if(!std::strcmp(reinterpret_cast<char*>(page+at+24),"hello"))found=true;}cursor=p.cursor;}while(!p.done);
    assert(found);release(root);OK(unregister_backend(mount));
  }
  ext::close(f);tree_check(m,directory,f.revision?"ext2-"+std::to_string(size):"rev0");pass(id);
}
static void sparse(Media& m,const char* id) {
  ext::Filesystem f;OK(ext::open(view(m),f));auto k=lookup(f,"sparse");BackendStat st{};OK(ext::operations().stat(&f,k,st));assert(st.size==5ull*1024*1024*1024+123&&st.allocated_bytes<1024*1024);
  u64 b=f.block_size,n=b/4;
  std::vector<u64> positions={0,12*b-1,12*b,(12+n)*b-1,(12+n)*b,(12+n+n*n)*b-1,(12+n+n*n)*b,0xfffffffeull,0x100000002ull,5ull*1024*1024*1024};
  for(u64 off:positions) {
    u8 out[12]{};auto r=ext::operations().read_at(&f,k,off,out,12);OK(r.status);assert(r.bytes==12);
    u8 expected[12]{};for(u64 p:positions)for(u32 i=0;i<4;++i)if(p+i>=off&&p+i<off+12)expected[p+i-off]=(u8)"EXT2"[i];
    assert(!std::memcmp(out,expected,12));
  }
  // The preceding byte must be returned even if the next index block fails.
  for (u32 level=0;level<3;++level) {
    const u64 boundary=(12+(level ? n : 0)+(level==2 ? n*n : 0))*b;
    m.fail_at=(u64)le(inode_bytes(m,f,k)+88+level*4)*b/512;
    u8 edge[2]{};
    auto part=ext::operations().read_at(&f,k,boundary-1,edge,2);
    EQ(part.status,Status::Io);assert(part.bytes==1 && edge[0]=='E');
    m.fail_at=~0ull;
  }
  u8 zeros[8192];std::memset(zeros,1,sizeof(zeros));auto r=ext::operations().read_at(&f,k,1024*1024,zeros,sizeof(zeros));OK(r.status);for(u8 v:zeros)assert(v==0);
  r=ext::operations().read_at(&f,k,st.size-2,zeros,32);OK(r.status);assert(r.bytes==2);
  r=ext::operations().read_at(&f,k,~0ull,zeros,32);OK(r.status);assert(r.bytes==0);
  ext::close(f);pass(id);
}
static void directories(Media& m) {
  ext::Filesystem f;OK(ext::open(view(m),f));MountRef mount;OK(register_backend(ext::operations(),&f,true,mount));OK(attach_root(mount));NodeRef root,dir;OK(vfs::root(mount,root));OK(vfs::lookup(root,{"indexed",7},dir));
  auto key=lookup(f,"indexed");assert(le(inode_bytes(m,f,key)+32)&0x1000);
  std::set<std::string> names;u64 cursor=0;bool end=false;u8 page[4096];
  for(u32 calls=0;!end&&calls<500;++calls) {
    DirectoryProgress progress{};OK(read_directory(dir,cursor,page,sizeof(page),progress));
    // Public v2 record layout: object key, next cookie, name length, kind.
    auto* header=reinterpret_cast<DirPageV2*>(page);(void)header;
    u32 used=0;
    while(used<progress.used) {
      const u8* p=page+used;u32 length=p[20]|(u32)p[21]<<8;
      names.emplace(reinterpret_cast<const char*>(p+24),length);used+=(24+length+1+7)&~7u;
    }
    assert(progress.cursor>cursor||progress.done);cursor=progress.cursor;end=progress.done;
  }
  assert(end&&names.size()==800);for(u32 i=0;i<800;++i){char name[80];std::snprintf(name,sizeof(name),"entry-%04u-abcdefghijklmnopqrstuvwxyz",i);assert(names.count(name));}
  DirectoryProgress invalid{};EQ(read_directory(dir,1,page,sizeof(page),invalid),Status::Again);
  for(const char* path:{"/indexed/.././hello","/indexed/../indexed/../hello"}){PathRef found;OK(resolve(ResolveMode::KernelAbsolute,nullptr,{path,(u32)std::strlen(path)},found));release(found);}
  PathRef absent;EQ(resolve(ResolveMode::KernelAbsolute,nullptr,{"/hello/missing",14},absent),Status::NotDirectory);
  EQ(resolve(ResolveMode::KernelAbsolute,nullptr,{"/hello/",7},absent),Status::NotDirectory);
  EQ(resolve(ResolveMode::KernelAbsolute,nullptr,{"/missing",8},absent),Status::NotFound);
  EQ(resolve(ResolveMode::KernelAbsolute,nullptr,{"/link",5},absent),Status::NotSupported);
  NodeRef file;OK(vfs::lookup(root,{"hello",5},file));u8 byte=0;EQ(vfs::write_at(file,0,&byte,1).status,Status::ReadOnly);EQ(vfs::truncate(file,0),Status::ReadOnly);release(file);
  release(dir);release(root);OK(detach_mount(mount));OK(unregister_backend(mount));ext::close(f);pass("indexed-directory");
}
#include "advanced-check.h"
int main(int argc,char** argv) {
  assert(argc==3||argc==4);std::string dir=argv[1];directory=dir;group=argv[2];if(argc==4)only=argv[3];auto a=load(dir,"ext2-1024.img"),b=load(dir,"ext2-2048.img"),c=load(dir,"ext2-4096.img"),old=load(dir,"rev0.img");
  if(enabled("block-1k"))geometry(a,1024,256,"block-1k");if(enabled("block-2k"))geometry(b,2048,256,"block-2k");if(enabled("block-4k"))geometry(c,4096,256,"block-4k");if(enabled("revision-zero"))geometry(old,1024,128,"revision-zero");
  if(enabled("inode-stride")) {
    auto m=load(dir,"stride512.img");ext::Filesystem f;OK(ext::open(view(m),f));assert(f.inode_size==512);auto k=lookup(f,"hello");char out[15];auto r=ext::operations().read_at(&f,k,0,out,15);OK(r.status);assert(r.bytes==15&&!std::memcmp(out,"PAVO real ext2\n",15));ext::close(f);pass("inode-stride");
  }
  if(enabled("shared-xattr")) {
    auto m=load(dir,"attrs.img");ext::Filesystem f;OK(ext::open(view(m),f));assert(f.inode_size==128);
    auto first=lookup(f,"hello"),second=lookup(f,"second");u32 acl=le(inode_bytes(m,f,first)+104);assert(acl&&acl==le(inode_bytes(m,f,second)+104));
    const u8* attrs=m.bytes.data()+(u64)acl*f.block_size;assert(le(attrs)==0xea020000&&le(attrs+4)==2);
    char out[15];for(u64 key:{first,second}){auto r=ext::operations().read_at(&f,key,0,out,15);OK(r.status);assert(r.bytes==15&&!std::memcmp(out,"PAVO real ext2\n",15));}
    ext::close(f);pass("shared-xattr");
  }
  if(enabled("sparse-1k"))sparse(a,"sparse-1k");if(enabled("sparse-2k"))sparse(b,"sparse-2k");if(enabled("sparse-4k"))sparse(c,"sparse-4k");if(enabled("indexed-directory"))directories(c);
  if(enabled("metadata-special")) {
    ext::Filesystem f;OK(ext::open(view(c),f));auto k=lookup(f,"hello");assert(k==lookup(f,"alias"));BackendStat st{};OK(ext::operations().stat(&f,k,st));assert(st.uid==70000&&st.gid==80000&&st.mode==06751&&st.links==2);
    for(const char* name:{"link","fifo","device"}){char out[32];auto r=ext::operations().read_at(&f,lookup(f,name),0,out,sizeof(out));EQ(r.status,Status::NotSupported);}
    EQ(ext::operations().stat(&f,7,st),Status::Corrupt);
    auto* disk_inode=inode_bytes(c,f,k);u32 saved=le(disk_inode+32);put(disk_inode+32,4);OK(ext::operations().stat(&f,k,st));put(disk_inode+32,0x200);EQ(ext::operations().stat(&f,k,st),Status::NotSupported);put(disk_inode+32,saved);
    ext::close(f);pass("metadata-special");
  }
  if(enabled("unsupported-features")) {
    for(u32 word=0;word<3;++word)for(u32 bit=0;bit<32;++bit){u32 mask=1u<<bit;const u32 allowed[]={0x38,2,7};if(mask&allowed[word])continue;auto bad=c;put(bad.bytes.data()+1024+92+word*4,le(bad.bytes.data()+1024+92+word*4)|mask);ext::Filesystem denied;EQ(ext::open(view(bad),denied),Status::NotSupported);}
    for(const char* image:{"ext3.img","ext4.img"}){auto bad=load(dir,image);ext::Filesystem denied;EQ(ext::open(view(bad),denied),Status::NotSupported);}
    auto m=c;put(m.bytes.data()+1024+96,0x42);ext::Filesystem f;EQ(ext::open(view(m),f),Status::NotSupported);
    m=c;put(m.bytes.data()+1024+92,4);EQ(ext::open(view(m),f),Status::NotSupported);pass("unsupported-features");
  }
  if(enabled("bad-geometry")) {
    auto m=c;put(m.bytes.data()+1024+4,0xffffffff);ext::Filesystem f;EQ(ext::open(view(m),f),Status::Corrupt);
    m=c;put(m.bytes.data()+4096+8,0xffffffff);EQ(ext::open(view(m),f),Status::Corrupt);
    m=c;put(m.bytes.data()+4096+4,le(m.bytes.data()+4096));EQ(ext::open(view(m),f),Status::Corrupt);
    m=c;put(m.bytes.data()+1024+32,1);put(m.bytes.data()+1024+36,1);put(m.bytes.data()+1024+40,16);put(m.bytes.data()+1024,le(m.bytes.data()+1028)*16);
    fail_alloc=1;EQ(ext::open(view(m),f),Status::Corrupt);fail_alloc=-1;pass("bad-geometry");
  }
  if(enabled("bad-data-pointer")) {
    auto m=c;ext::Filesystem f;OK(ext::open(view(m),f));auto k=lookup(f,"hello");put(inode_bytes(m,f,k)+40,f.blocks);char out[20];EQ(ext::operations().read_at(&f,k,0,out,20).status,Status::Corrupt);
    put(inode_bytes(m,f,k)+40,f.groups[0].table);EQ(ext::operations().read_at(&f,k,0,out,20).status,Status::Corrupt);
    k=lookup(f,"sparse");put(inode_bytes(m,f,k)+40+14*4,f.blocks);u64 n=f.block_size/4;EQ(ext::operations().read_at(&f,k,(12+n+n*n)*f.block_size,out,20).status,Status::Corrupt);
    ext::close(f);
    for(const char* image:{"ext2-1024.img","plain.img"}){auto bad=load(dir,image);ext::Filesystem fs;OK(ext::open(view(bad),fs));auto key=lookup(fs,"hello");
      for(u32 g:{0u,2u,6u}){if(g&&std::string(image)!="plain.img")continue;u32 start=fs.first+g*fs.per_group;
        for(u32 block:{start,start+1,fs.groups[g].bitmap,fs.groups[g].inode_bitmap,fs.groups[g].table}){put(inode_bytes(bad,fs,key)+40,block);EQ(ext::operations().read_at(&fs,key,0,out,15).status,Status::Corrupt);}}
      ext::close(fs);
    }
    pass("bad-data-pointer");
  }
  if(enabled("bad-directory")) {
    auto m=c;ext::Filesystem f;OK(ext::open(view(m),f));u32 block=le(inode_bytes(m,f,2)+40);u8* data=m.bytes.data()+(u64)block*f.block_size;
    u32 bad=24+(data[28]|(u32)data[29]<<8);data[bad+4]=0;data[bad+5]=0;
    u64 key=0;EQ(ext::operations().lookup(&f,2,{"hello",5},key),Status::Corrupt);
    MountRef mount;NodeRef root;OK(register_backend(ext::operations(),&f,true,mount));OK(vfs::root(mount,root));u8 page[4096];DirectoryProgress p{};
    OK(read_directory(root,0,page,sizeof(page),p));assert(p.count==1&&p.cursor==bad&&!p.done);
    EQ(read_directory(root,p.cursor,page,sizeof(page),p),Status::Corrupt);release(root);OK(unregister_backend(mount));
    ext::close(f);pass("bad-directory");
  }
  if(enabled("partial-io")) {
    auto m=c;ext::Filesystem f;OK(ext::open(view(m),f));auto k=lookup(f,"sparse");u32 block=le(inode_bytes(m,f,k)+40);m.fail=(u64)block*f.block_size+512;
    u8 out[1024];auto r=ext::operations().read_at(&f,k,0,out,sizeof(out));EQ(r.status,Status::Io);assert(r.bytes==512);ext::close(f);
    check_run_errors(m);
    auto failed=c;ext::Filesystem fs;OK(ext::open(view(failed),fs));MountRef mount;OK(register_backend(ext::operations(),&fs,true,mount));NodeRef root,dir;OK(vfs::root(mount,root));OK(vfs::lookup(root,{"indexed",7},dir));auto blocks=directory_blocks(failed,fs,lookup(fs,"indexed"));assert(blocks.size()>2);failed.fail_at=(u64)blocks[2]*fs.block_size/512;
    std::vector<u8> page(65536);DirectoryProgress p{};OK(read_directory(dir,0,page.data(),page.size(),p));assert(p.count>0&&!p.done);EQ(read_directory(dir,p.cursor,page.data(),page.size(),p),Status::Io);
    release(dir);release(root);OK(unregister_backend(mount));ext::close(fs);pass("partial-io");
  }
  if(enabled("allocation-rollback")) {
    ext::Filesystem f;OK(ext::open(view(c),f));auto k=lookup(f,"continuous");fail_alloc=0;char out[10];EQ(ext::operations().read_at(&f,k,12ull*f.block_size,out,10).status,Status::NoMemory);fail_alloc=-1;ext::close(f);
    volume::Inventory inv{&c,[](void* p,u32,fs::block::Device& d){d=static_cast<Media*>(p)->device();return Status::Ok;},1};volume::Policy policy;policy.allow_raw=true;volume::Claims claims;
    fs::block::Volume writable;OK(fs::block::Volume::create(c.device(),0,c.size()/512,false,fs::block::VolumePurpose::Filesystem,writable));
    for(bool disk_failure:{false,true}) {
      bool succeeded=false;
      for(u32 i=0;i<10000&&!succeeded;++i){
        ext::Mounted mounted;c.reads=0;c.fail_nth=disk_failure?i+1:0;fail_alloc=disk_failure?-1:(int)i;
        Status result=ext::mount(inv,policy,claims,mounted);fail_alloc=-1;c.fail_nth=0;
        if(result==Status::Ok){if(disk_failure)assert(i+1>c.reads);OK(detach_mount(mounted.mount));OK(unregister_backend(mounted.mount));ext::close(mounted.filesystem);OK(claims.release(mounted.selected.claim));succeeded=true;}
        else {EQ(result,disk_failure?Status::Io:Status::NoMemory);assert(!mounted.filesystem.groups&&!mounted.mount.valid()&&!mounted.selected.claim);}
        u64 exclusive=0;OK(claims.acquire(writable,exclusive));OK(claims.release(exclusive));
        PathRef absent;EQ(namespace_root(absent),Status::NotFound);assert(!allocations&&!ext2_inode_pins&&!ext2_temporary_buffers&&!vfs_volume_claims);
      }
      assert(succeeded);
    }
    pass("allocation-rollback");
  }
  if(enabled("mount-rollback")) {
    volume::Inventory inv{&c,[](void* p,u32,fs::block::Device& d){d=static_cast<Media*>(p)->device();return Status::Ok;},1};volume::Policy policy;policy.allow_raw=true;volume::Claims claims;
    ext::Mounted mounted;OK(ext::mount(inv,policy,claims,mounted));PathRef path;OK(namespace_root(path));release(path);
    ext::Mounted other;EQ(ext::mount(inv,policy,claims,other),Status::Busy);assert(!other.mount.valid()&&!other.filesystem.groups&&!other.selected.claim);
    OK(detach_mount(mounted.mount));OK(unregister_backend(mounted.mount));ext::close(mounted.filesystem);OK(claims.release(mounted.selected.claim));pass("mount-rollback");
  }
  if(enabled("selection-identity")) {
    volume::Inventory inv{&c,[](void* p,u32 slot,fs::block::Device& d){d=static_cast<Media*>(p)->device(slot+1);return Status::Ok;},2};volume::Policy policy;policy.allow_raw=true;volume::Claims claims;volume::Selected selected;
    EQ(volume::select(inv,{nullptr,ext::inspect},policy,claims,selected),Status::Exists);assert(!selected.claim);
    inv.count=1;policy.mode=volume::SelectionMode::MatchUuid;policy.expected.bytes[0]=1;EQ(volume::select(inv,{nullptr,ext::inspect},policy,claims,selected),Status::NotFound);
    volume::ProbeInfo info;OK(ext::inspect(nullptr,view(c),info));policy.expected=info.uuid;OK(volume::select(inv,{nullptr,ext::inspect},policy,claims,selected));OK(claims.release(selected.claim));selected={};
    auto bad=c;put(bad.bytes.data()+1028,0xffffffff);auto ext4=load(dir,"ext4.img");auto other=c;other.bytes[1024+104]^=1;std::vector<Media*> disks={&bad,&ext4,&other,&c};
    inv={&disks,[](void* p,u32 slot,fs::block::Device& d){d=(*static_cast<std::vector<Media*>*>(p))[slot]->device(slot+1);return Status::Ok;},4};
    OK(volume::select(inv,{nullptr,ext::inspect},policy,claims,selected));assert(selected.view.device_identity()==4&&selected.skipped==3&&selected.skip_reason[0]==Status::Corrupt&&selected.skip_reason[1]==Status::NotSupported);OK(claims.release(selected.claim));pass("selection-identity");
  }
  if(enabled("partition-view")) {
    auto m=c;std::vector<u8> bytes(c.bytes.size()+2048*512);std::memcpy(bytes.data()+2048*512,c.bytes.data(),c.bytes.size());m.bytes.swap(bytes);m.bytes[510]=0x55;m.bytes[511]=0xaa;m.bytes[450]=0x83;put(m.bytes.data()+454,2048);put(m.bytes.data()+458,(u32)c.bytes.size()/512);
    volume::Inventory inv{&m,[](void* p,u32,fs::block::Device& d){d=static_cast<Media*>(p)->device();return Status::Ok;},1};volume::Policy policy;volume::Claims claims;volume::Selected chosen;OK(volume::select(inv,{nullptr,ext::inspect},policy,claims,chosen));assert(chosen.view.start_sector()==2048);OK(claims.release(chosen.claim));pass("partition-view");
  }
  advanced(dir,a,b,c);
}
