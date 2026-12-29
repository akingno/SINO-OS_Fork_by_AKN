#define main image_reader_main
#include "../sector-fixture.h"
#include "../../host/ext2/image/reader.cpp"
#undef main
#include "../../../src32/fs/ext2/startup.h"
struct Writable {
  std::vector<u8> bytes;u32 writes=0;bool readonly=false;
  static Status read(void* p,u64 lba,u8* b){auto& m=*static_cast<Writable*>(p);if((u64)lba*512+512>m.bytes.size())return Status::Io;std::memcpy(b,m.bytes.data()+lba*512,512);return Status::Ok;}
  static Status write(void* p,u64 lba,const u8* b){auto& m=*static_cast<Writable*>(p);assert(!m.readonly);++m.writes;if((u64)lba*512+512>m.bytes.size())return Status::Io;std::memcpy(m.bytes.data()+lba*512,b,512);return Status::Ok;}
  static Status flush(void*){return Status::Ok;}
  static Status device(void* p,u32 slot,fs::block::Device& d){auto& m=*static_cast<Writable*>(p);d={100+slot,m.bytes.size()/512,512,m.readonly,p,fs::block::test_ops<read, write, flush>()};return Status::Ok;}
};
static void baseline(){assert(!allocations&&!vfs_live_nodes&&!vfs_mount_references&&!vfs_volume_claims&&!ext2_inode_pins);PathRef r;EQ(namespace_root(r),Status::NotFound);}
static void workspace_status(bool readonly){PathRef p;OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/home/user",10},p));NodeStat st{};OK(stat(p.node,st));assert(st.kind==NodeKind::Directory&&st.readonly==readonly);release(p);}
int main(int argc,char** argv){
  assert(argc==2);std::string dir=argv[1];auto sys=load(dir,"system.ext2");const auto original=sys.bytes;
  fs::block::MemoryDevice memory;fs::block::Device device;OK(memory.initialize(sys.bytes.data(),(u32)sys.bytes.size(),99,device));fs::block::Volume system;OK(fs::block::Volume::create(device,0,device.sectors,true,fs::block::VolumePurpose::Filesystem,system));
  volume::Policy policy;policy.allow_raw=true;policy.readonly=false;volume::Claims claims;
  {
    Writable data{load(dir,"no-user.img").bytes};ext::Startup state;OK(ext::prepare_startup(system,{&data,Writable::device,1},policy,claims,state));OK(state.data_status);workspace_status(false);assert(data.writes);assert(data.bytes[1082]==1 && data.bytes[1083]==0); // initial user commit
    PathRef boot;OK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/boot/pvsh.xqtb",15},boot));NodeStat st{};OK(stat(boot.node,st));assert(st.readonly);release(boot);
    OK(ext::release_startup(claims,state));baseline();assert(original==sys.bytes);std::ofstream out(dir+"/created-user.img",std::ios::binary);out.write((const char*)data.bytes.data(),data.bytes.size());assert(out.good());
  }
  std::puts("PASS ext2.startup.writable");
  for(int variant=0;variant<4;++variant){
    Writable data{load(dir,"no-user.img").bytes};if(variant==1)data.bytes[1080]=0;if(variant==3)data.readonly=true;const auto before=data.bytes;
    ext::Startup state;OK(ext::prepare_startup(system,{&data,Writable::device,variant==0?0u:variant==2?2u:1u},policy,claims,state));assert(state.data_status!=Status::Ok);assert(!state.data.mount.valid());workspace_status(true);
    OK(ext::release_startup(claims,state));baseline();assert(data.bytes==before&&!data.writes);
  }
  for (int variant=0; variant<3; ++variant) {
    Writable data{load(dir,"no-user.img").bytes};
    if (variant==0) std::memcpy(data.bytes.data()+1128,sys.bytes.data()+1128,16);
    if (variant==1) std::memcpy(data.bytes.data()+1144,"PAVO-SYSTEM",11);
    if (variant==2) std::memset(data.bytes.data()+1144,0,16);
    const auto before=data.bytes;
    ext::Startup state;
    OK(ext::prepare_startup(system,{&data,Writable::device,1},policy,claims,state));
    EQ(state.data_status,variant==2 ? Status::BadLabel : Status::NotFound);
    assert(!state.data.mount.valid() && !data.writes && data.bytes==before);
    OK(ext::release_startup(claims,state));baseline();
  }
  std::puts("PASS ext2.startup.fallback");
  {
    Writable data{load(dir,"empty-data.ext2").bytes};data.readonly=true;ext::Startup state;OK(ext::prepare_startup(system,{&data,Writable::device,1},policy,claims,state));OK(state.data_status);workspace_status(true);assert(state.data.mount.valid()&&!data.writes);OK(ext::release_startup(claims,state));baseline();
  }
  std::puts("PASS ext2.startup.readonly");
  {
    auto missing=load(dir,"no-program.img");fs::block::MemoryDevice m;fs::block::Device d;OK(m.initialize(missing.bytes.data(),(u32)missing.bytes.size(),88,d));fs::block::Volume v;OK(fs::block::Volume::create(d,0,d.sectors,true,fs::block::VolumePurpose::Filesystem,v));
    Writable data{load(dir,"empty-data.ext2").bytes};ext::Startup state;EQ(ext::prepare_startup(v,{&data,Writable::device,1},policy,claims,state),Status::NotFound);baseline();
    OK(ext::prepare_startup(system,{&data,Writable::device,0},policy,claims,state));ext::Startup collision;EQ(ext::prepare_startup(system,{&data,Writable::device,0},policy,claims,collision),Status::Busy);workspace_status(true);OK(ext::release_startup(claims,state));baseline();
  }
  std::puts("PASS ext2.startup.rollback");return 0;
}
