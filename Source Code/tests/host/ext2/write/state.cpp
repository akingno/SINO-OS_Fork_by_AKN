#include "../../sector-fixture.h"
#include "../../../../src32/rtc.h"
extern "C" int rtc_read(RtcDateTime* p) { *p={2026,12,25,12,0,0}; return 0; }
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
#include "../../../../src32/fs/ext2/write.h"
#include "../../../../src32/disk.h"
using namespace vfs;
namespace ext = fs::ext2;
namespace wr = ext::write;
static u32 allocations;
static int fail_alloc = -1;
extern "C" void* kmalloc(u32 bytes) {
  if (!fail_alloc) { return nullptr; } if (fail_alloc > 0) { --fail_alloc; }
  void* p = std::malloc(bytes); if (p) ++allocations; return p;
}
extern "C" void* kzalloc(u32 bytes) { void* p = kmalloc(bytes); if (p) std::memset(p, 0, bytes); return p; }
extern "C" void kfree(void* p) { if (p) { assert(allocations); --allocations; std::free(p); } }
Disk disks[4];
u32 disk_read(int, u64, u32,u8*) { return 0; }
u32 disk_write(int, u64, u32,const u8*) { return 0; }
int disk_flush(int) { return 0; }
static void check(Status actual, Status expected, int line) {
  if (actual != expected) { std::fprintf(stderr,"line %d: %d != %d\n",line,(int)actual,(int)expected); std::abort(); }
}
#define EQ(a,b) check(a,b,__LINE__)
#define OK(a) EQ(a,Status::Ok)
struct Media {
  std::vector<u8> bytes;
  std::ofstream* trace = nullptr;
  u32 writes = 0, flushes = 0, reads = 0, commands = 0, fail_command = 0, fail_read = 0;
  u32 watch_first = 0, watch_begin = ~0u, watch_end = 0;
  static Status read(void* p,u64 lba,u8* out) {
    auto& m=*static_cast<Media*>(p); ++m.reads;
    if(m.reads==m.fail_read) { return Status::Io; }
    assert((u64)lba*512+512<=m.bytes.size()); std::memcpy(out,m.bytes.data()+(u64)lba*512,512); return Status::Ok;
  }
  static Status write(void* p,u64 lba,const u8* in) {
    auto& m=*static_cast<Media*>(p); ++m.writes;
    ++m.commands;
    if(m.trace) { m.trace->write((const char*)&lba,4); m.trace->write((const char*)in,512); }
    if(lba>=m.watch_begin && lba<m.watch_end && !m.watch_first) { m.watch_first=m.commands; }
    if (m.commands==m.fail_command) return Status::Io;
    assert((u64)lba*512+512<=m.bytes.size()); std::memcpy(m.bytes.data()+(u64)lba*512,in,512); return Status::Ok;
  }
  static Status flush(void* p) {
    auto& m=*static_cast<Media*>(p); ++m.flushes;
    if(m.trace) { const u32 marker=~0u; m.trace->write((const char*)&marker,4); }
    return ++m.commands==m.fail_command ? Status::Io : Status::Ok;
  }
  fs::block::Volume volume(bool readonly) {
    fs::block::Device device{1,bytes.size()/512,512,false,this,fs::block::test_ops<read, write, flush>()};
    fs::block::Volume out; OK(fs::block::Volume::create(device,0,device.sectors,readonly,fs::block::VolumePurpose::Filesystem,out)); return out;
  }
};
struct Fixture {
  Media media; ext::Filesystem fs; wr::Session session;
  Fixture(const std::string& dir,const char* name) {
    std::ifstream input(dir+"/"+name+".img",std::ios::binary); assert(input.good());
    media.bytes.assign(std::istreambuf_iterator<char>(input),{});
    // Reuse the production geometry parser; only the private device view is writable.
    OK(ext::open(media.volume(true),fs)); fs.volume=media.volume(false);
  }
  ~Fixture() { wr::close(session); ext::close(fs); }
};
static void pass(const char* name) { assert(!allocations); std::printf("PASS ext2.write.%s\n",name); }
static void admission(const std::string& dir) {
  Fixture f(dir,"ext2-1024"); auto original=f.media.bytes;
  f.fs.state=0; EQ(wr::open(f.fs,f.session),Status::Corrupt); f.fs.state=3; EQ(wr::open(f.fs,f.session),Status::Corrupt);
  f.fs.state=1;
  fail_alloc=0; EQ(wr::open(f.fs,f.session),Status::NoMemory); fail_alloc=-1; assert(!f.session.superblock);
  f.fs.volume=f.media.volume(true); EQ(wr::open(f.fs,f.session),Status::Invalid);
  f.fs.volume=f.media.volume(false); OK(wr::open(f.fs,f.session)); assert(!f.media.writes && !f.media.flushes && f.media.bytes==original);
}
static void state_roundtrip(const std::string& dir) {
  for(const char* name:{"ext2-1024","ext2-2048","ext2-4096","rev0","plain","stride512"}) {
    Fixture f(dir,name); auto expected=f.media.bytes; OK(wr::open(f.fs,f.session));
    // Ordinary dirty/clean transitions preserve every backup byte.
    OK(wr::dirty(f.fs,f.session)); assert(f.session.state==wr::State::Dirty && !(f.media.bytes[1082]&1));
    const u32 writes=f.media.writes; OK(wr::dirty(f.fs,f.session)); assert(f.media.writes==writes);
    auto result=wr::commit(f.fs,f.session); OK(result.status); assert(result.sequence==1 && f.session.state==wr::State::Clean);
    assert(f.media.bytes==expected); // Every other inode/SB/GDT byte and group number preserved.
  }
}
static void blockers(const std::string& dir) {
  Fixture f(dir,"ext2-4096"); OK(wr::open(f.fs,f.session));
  u32* blockers[]={&f.session.private_inodes,&f.session.unlinked_pins,&f.session.reclaim_tasks,&f.session.repair_records};
  for(auto* blocker:blockers) {
    OK(wr::dirty(f.fs,f.session)); *blocker=1; const u32 writes=f.media.writes;
    auto result=wr::commit(f.fs,f.session); OK(result.status); assert(result.sequence && f.session.state==wr::State::Dirty && f.media.writes==writes);
    *blocker=0; OK(wr::commit(f.fs,f.session).status); assert(f.session.state==wr::State::Clean);
  }
}
static void failures(const std::string& dir) {
  u32 count=0;
  { Fixture f(dir,"plain"); OK(wr::open(f.fs,f.session)); OK(wr::dirty(f.fs,f.session)); OK(wr::commit(f.fs,f.session).status); count=f.media.commands; }
  for(u32 command=1;command<=count;++command) {
    Fixture f(dir,"plain"); OK(wr::open(f.fs,f.session)); f.media.fail_command=command;
    auto status=wr::dirty(f.fs,f.session);
    if(status==Status::Ok) status=wr::commit(f.fs,f.session).status;
    EQ(status,Status::Io); assert(f.session.state==wr::State::Faulted && !f.session.sequence);
    const u32 calls=f.media.commands,reads=f.media.reads;
    EQ(wr::dirty(f.fs,f.session),Status::Io); EQ(wr::commit(f.fs,f.session).status,Status::Io);
    EQ(wr::access(f.session),Status::Io); EQ(wr::failed(f.session,Status::Corrupt),Status::Io);
    assert(f.media.commands==calls && f.media.reads==reads);
  }
}
static void limits() {
  assert(wr::maximum_length(1024)==17247252480ull);
  assert(wr::maximum_length(2048)==275415851008ull);
  assert(wr::maximum_length(4096)==2196873666560ull);
  assert(!wr::maximum_length(512));
  u32 value=123; OK(wr::calendar_seconds(1970,1,1,0,0,0,value)); assert(value==0);
  OK(wr::calendar_seconds(2000,2,29,0,0,0,value)); assert(value==951782400);
  OK(wr::calendar_seconds(2106,2,7,6,28,15,value)); assert(value==0xffffffffu);
  EQ(wr::calendar_seconds(2106,2,7,6,28,16,value),Status::FileTooLarge); assert(value==0xffffffffu);
  EQ(wr::calendar_seconds(2100,2,29,0,0,0,value),Status::Invalid);
}
int main(int argc,char** argv) {
  assert(argc==2); const std::string dir=argv[1];
  admission(dir); pass("state-admission"); state_roundtrip(dir); pass("state-roundtrip");
  blockers(dir); pass("state-blockers"); failures(dir); pass("state-failures"); limits(); pass("limits-time");
  return 0;
}
