#include "../../../src32/vfs/cached_read.h"
// Exercise the same read planner against real ext2 blocks; the VM suite owns
// physical frame allocation, pinning and high mapping coverage.
struct FixturePages {
  using Pin = const u8*;
  std::map<u64,std::vector<u8>> pages;
  bool get(u64 index, Pin& pin) {
    auto it = pages.find(index);
    if (it == pages.end()) { return false; }
    pin = it->second.data();
    return true;
  }
  void copy(Pin pin,u32 pos,void* out,u32 count) { std::memcpy(out,pin+pos,count); }
  void put(u64 index,const u8* bytes,u32 n,u32 = 0) { pages[index].assign(bytes,bytes+n); }
  u8* scratch() { return static_cast<u8*>(kmalloc(4096)); }
  void free_scratch(u8* p) { kfree(p); }
};
static FixturePages fixture_pages;
static IoResult cachedFixture(const BackendOps& ops,void* ctx,FileIdentity file,u64 length,u64 pos,void* out,u32 n) {
  return vfs::detail::read_pages(fixture_pages,ops,ctx,file,length,pos,out,n);
}
static Media load_segments(const std::string& dir) {
  std::ifstream in(dir+"/large.segments",std::ios::binary);assert(in.good());u8 header[16];assert(bool(in.read(reinterpret_cast<char*>(header),16)));assert(!std::memcmp(header,"PAVOSEG1",8));
  Media m;m.capacity=le64(header+8);u8 record[12];u64 last=0;
  while(in.read(reinterpret_cast<char*>(record),12)) {
    u64 offset=le64(record);u32 length=le(record+8);assert(offset>=last&&!(offset%512)&&length&&!(length%512)&&offset+length<=m.capacity);
    std::vector<u8> bytes(length);assert(bool(in.read(reinterpret_cast<char*>(bytes.data()),length)));m.segments.emplace(offset,std::move(bytes));last=offset+length;
  }
  assert(in.eof());return m;
}
static std::vector<u32> directory_blocks(Media& medium,ext::Filesystem& fs,u64 key) {
  const u8* in=inode_bytes(medium,fs,key);u32 count=le(in+4)/fs.block_size;std::vector<u32> blocks;
  for(u32 i=0;i<count;++i){u32 block=i<12?le(in+40+i*4):le(medium.bytes.data()+(u64)le(in+88)*fs.block_size+(i-12)*4);assert(block);blocks.push_back(block);}
  return blocks;
}
// Exercise raw backend reads on the disposable 4 KiB copy in partial-io.
static void check_run_errors(Media& m) {
  m.fail=~0ull;
  ext::Filesystem f; OK(ext::open(view(m),f));
  const u64 key=lookup(f,"continuous");
  u8* in=inode_bytes(m,f,key);
  const u32 b=f.block_size, first=le(in+40);
  assert(b==4096 && le(in+44)==first+1);
  u8 data[4*4096];
  auto read=[&](u32 offset,u32 count) {
    m.requests.clear();
    return ext::operations().read_at(&f,key,offset,data,count);
  };
  m.trace=true;
  put(in+48,f.blocks);
  auto r=read(0,3*b);
  EQ(r.status,Status::Corrupt);assert(r.bytes==2*b);
  // Error in the pending run takes priority. Do not retry the failed sector.
  m.fail_at=(u64)(first+1)*8+2;
  m.hits.clear();
  r=read(0,3*b);
  EQ(r.status,Status::Io);assert(r.bytes==b+1024 && m.hits[m.fail_at]==1);
  assert(m.requests.back()==std::make_pair((u64)first*8,16u));
  m.fail_at=~0ull;
  // First two blocks continuous, then a hole and a non-adjacent block.
  put(in+48,0);put(in+52,first);
  put(in+4,3*b+37);
  std::memset(data,0xff,sizeof(data));
  r=read(17,sizeof(data));
  OK(r.status);assert(r.bytes==3*b+20 && data[r.bytes]==0xff);
  const auto* src=m.bytes.data()+(u64)first*b;
  assert(!std::memcmp(data,src+17,2*b-17));
  for(u32 j=2*b-17;j<3*b-17;++j) assert(data[j]==0);
  assert(!std::memcmp(data+3*b-17,src,37));
  put(in+48,first); // fragment without a hole
  r=read(0,3*b);
  OK(r.status);assert(r.bytes==3*b && !std::memcmp(data+2*b,src,b));
  assert(m.requests.size()>=2);
  assert(m.requests[m.requests.size()-2]==std::make_pair((u64)first*8,16u));
  assert(m.requests.back()==std::make_pair((u64)first*8,8u));
  ext::close(f);
}
static void advanced(const std::string& dir,Media& a,Media& b,Media& c) {
  if(enabled("plain")) {
    auto plain=load(dir,"plain.img");ext::Filesystem f;OK(ext::open(view(plain),f));assert(!(f.ro_compat&1)&&!(f.incompat&2)&&!(f.compat&0x30));ext::close(f);
    tree_check(plain,dir,"plain");pass("plain");
  }
  if(enabled("read-counts")) {
    for(Media* m:{&a,&b,&c}) {
      m->hits.clear();ext::Filesystem f;OK(ext::open(view(*m),f));
      const u32 gdt=(f.first+1)*(f.block_size/512);
      const u32 sectors=((f.group_count*32+f.block_size-1)/f.block_size)*(f.block_size/512);
      for(u32 sector=0;sector<sectors;++sector){assert(m->hits[gdt+sector]==1);}
      MountRef mount;OK(register_backend(ext::operations(),&f,true,mount,false,cachedFixture));NodeRef root,file,gaps;OK(vfs::root(mount,root));OK(vfs::lookup(root,{"continuous",10},file));
      auto key=lookup(f,"continuous");u32 indirect=le(inode_bytes(*m,f,key)+88);assert(indirect);u64 inode_offset=(u64)f.groups[(key-1)/f.inodes_per_group].table*f.block_size+((key-1)%f.inodes_per_group)*f.inode_size;
      const u64 start=(u64)le(m->bytes.data()+(u64)indirect*f.block_size)*f.block_size/512;
      m->trace=true;m->requests.clear();
      m->hits.clear();m->reads=0;u8 data[65536];auto r=vfs::read_at(file,12ull*f.block_size,data,sizeof(data));OK(r.status);assert(r.bytes==sizeof(data));
      for(u32 sector=0;sector<f.block_size/512;++sector)assert(m->hits[indirect*(f.block_size/512)+sector]==1);
      assert(m->hits[(u32)(inode_offset/512)]==1);
      assert(m->requests.size()==3 && m->requests.back()==std::make_pair(start,128u));
      u32 reads=m->reads;u8 warm[65536];
      r=vfs::read_at(file,12ull*f.block_size,warm,sizeof(warm));OK(r.status);
      assert(r.bytes==sizeof(warm)&&m->reads==reads&&!std::memcmp(data,warm,sizeof(data)));
      // A hot middle page splits two cold runs without changing their offsets.
      fixture_pages.pages.clear();
      const u64 first = 12ull * f.block_size;
      r = vfs::read_at(file, first+4096, warm, 4096); OK(r.status);
      m->hits.clear();
      r = vfs::read_at(file, first+3, warm, 12279); OK(r.status);
      assert(r.bytes==12279 && !std::memcmp(data+3,warm,r.bytes));
      for (u32 j=8;j<16;++j) assert(!m->hits[start+j]);
      m->trace=false;
      reads = m->reads;
      r = vfs::read_at(file, first, warm, 12288); OK(r.status);
      assert(r.bytes==12288 && m->reads==reads && !std::memcmp(data,warm,r.bytes));
      fixture_pages.pages.clear();release(file);
      OK(vfs::lookup(root,{"sparse",6},file));
      const u64 tail=5ull*1024*1024*1024;
      for(u64 at:{1024ull*1024-1,5ull*1024*1024*1024}) {
        u32 expected=at==tail?123:512;
        r=vfs::read_at(file,at,data,512);OK(r.status);assert(r.bytes==expected);
        reads=m->reads;
        r=vfs::read_at(file,at,warm,512);OK(r.status);
        assert(r.bytes==expected&&m->reads==reads&&!std::memcmp(data,warm,expected));
        if(at==tail){assert(!std::memcmp(data,"EXT2",4));}
        else {for(u32 i=0;i<expected;++i){assert(!data[i]);}}
      }
      fixture_pages.pages.clear();release(file);
      OK(vfs::lookup(root,{"gaps",4},gaps));auto gap_key=lookup(f,"gaps");auto blocks=directory_blocks(*m,f,gap_key);assert((u64)blocks.size()*f.block_size>65536);
      u64 cookie=0;DirectoryProgress progress{};u32 total=0,pages=0;bool empty_progress=false;
      do {
        m->hits.clear();OK(read_directory(gaps,cookie,data,sizeof(data),progress));assert(progress.done||progress.cursor>cookie);
        u32 sectors=0;for(u32 block:blocks)for(u32 i=0;i<f.block_size/512;++i)sectors+=m->hits[block*(f.block_size/512)+i];
        assert(sectors<=128);if(!progress.count&&progress.cursor>cookie)empty_progress=true;cookie=progress.cursor;total+=progress.count;assert(++pages<20);
      }while(!progress.done);
      assert(total==2&&pages>=2&&empty_progress);
      u64 last=0;const char* name="gap-1999-abcdefghijklmnopqrstuvwxyz-abcdefghijklmnopqrstuvwxyz";
      OK(ext::operations().lookup(&f,gap_key,{name,(u32)std::strlen(name)},last));assert(last);
      release(gaps);release(root);OK(unregister_backend(mount));ext::close(f);
      // Probe is superblock-only; GDT sectors are read once per mount.
      m->hits.clear();volume::ProbeInfo info;OK(ext::inspect(nullptr,view(*m),info));assert(m->hits.size()==2&&m->hits[2]==1&&m->hits[3]==1);
    }
    pass("read-counts");
  }
  if(enabled("large-volume")) {
    auto large=load_segments(dir);assert(large.size()>127ull*1024*1024*1024&&large.size()<128ull*1024*1024*1024);
    tree_check(large,dir,"large");ext::Filesystem f;OK(ext::open(view(large),f));MountRef mount;OK(register_backend(ext::operations(),&f,true,mount));
    auto rows=manifest(dir,"large");bool read=false;
    for(const auto& row:rows)if(row.type=='f') {NodeRef file;named_node(mount,row.path,file);large.hits.clear();u8 bytes[100];auto r=vfs::read_at(file,0,bytes,sizeof(bytes));OK(r.status);assert(r.bytes==20&&!std::memcmp(bytes,"PAVO at the far end\n",20));assert(!large.hits.empty()&&(u64)large.hits.rbegin()->first*512>large.size()*15/16);release(file);read=true;}
    assert(read);OK(unregister_backend(mount));ext::close(f);pass("large-volume");
  }
  if(enabled("child-mount")) {
    volume::Claims claims;volume::Policy policy;policy.allow_raw=true;
    volume::Inventory inv{&c,[](void* p,u32,fs::block::Device& d){d=static_cast<Media*>(p)->device();return Status::Ok;},1};
    ext::Mounted root,child;OK(ext::mount(inv,policy,claims,root));PathRef covered;OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/empty-dir",10},covered));
    auto second=c;inv={&second,[](void* p,u32,fs::block::Device& d){d=static_cast<Media*>(p)->device(2);return Status::Ok;},1};
    OK(ext::mount(inv,policy,claims,child,&covered));release(covered);
    PathRef path;OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/empty-dir/hello",16},path));assert(mount_identity(path.mount)==mount_identity(child.mount));char bytes[20]{};auto result=vfs::read_at(path.node,0,bytes,sizeof(bytes));OK(result.status);assert(result.bytes==15&&!std::memcmp(bytes,"PAVO real ext2\n",15));release(path);
    OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/empty-dir/..",13},path));assert(mount_identity(path.mount)==mount_identity(root.mount)&&detail::Access::get(path.node)->key==2);release(path);
    OK(detach_mount(child.mount));OK(unregister_backend(child.mount));ext::close(child.filesystem);OK(claims.release(child.selected.claim));
    OK(detach_mount(root.mount));OK(unregister_backend(root.mount));ext::close(root.filesystem);OK(claims.release(root.selected.claim));pass("child-mount");
  }
  if(enabled("inode-state")) {
    auto m=c;ext::Filesystem f;OK(ext::open(view(m),f));u64 key=lookup(f,"hello");BackendStat stat{};
    for(u64 reserved=1;reserved<f.first_inode;++reserved)if(reserved!=2)EQ(ext::operations().stat(&f,reserved,stat),Status::Corrupt);
    auto* bytes=inode_bytes(m,f,key);u8 saved[128];std::memcpy(saved,bytes,128);
    bytes[26]=bytes[27]=0;EQ(ext::operations().stat(&f,key,stat),Status::Corrupt);std::memcpy(bytes,saved,128);
    put(bytes+20,1);EQ(ext::operations().stat(&f,key,stat),Status::Corrupt);std::memcpy(bytes,saved,128);
    for(u32 flag:{0x200u,0x800u,0x80000u,0x10000000u}){put(bytes+32,flag);EQ(ext::operations().stat(&f,key,stat),Status::NotSupported);}std::memcpy(bytes,saved,128);
    put(bytes+32,4);OK(ext::operations().stat(&f,key,stat));ext::close(f);pass("inode-state");
  }
}
