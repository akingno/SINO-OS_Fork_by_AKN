// Fixed 6730b development target. The private PIIX fixture has its own serial.
// Neither route can write outside the second partition, even via disk_write.
#include "lib/kstring.h"
#include "fs/ext2/volume_label.h"
#include "vfs/volume.h"
namespace {
constexpr u32 HpStart=2097152, HpEnd=4194304;
HpIssue hpIssue;
bool hpIdentified, hpAllowed, hpFault, hpMountedCandidate;
#if PAVONIS_DEBUG_LOG && !PAVONIS_REMOTE
bool hpRawFixture;
constexpr u32 HpBufferSectors=130; // 128 test sectors and both sentinels
#else
constexpr u32 HpBufferSectors=4;
#endif
void hpIdentity(const u16* w) {
  const u32 serial=digest(reinterpret_cast<const u8*>(w+10),20);
  const bool hp=pciRead(0xfa,0)==0x29288086 && serial==0xcc9d6fc9;
  constexpr char fixtureSerial[]="PAVO-PRIVATE-TEST   ";
  static_assert(sizeof(fixtureSerial)==21);
  bool fixture=pciRead(0xfa,0)==~0u && pciRead(9,0)==0x70108086;
  const auto* ataSerial=reinterpret_cast<const u8*>(w+10);
  for (unsigned i=0;i<20;++i) {
    if (ataSerial[i^1u]!=fixtureSerial[i]) {
      fixture=false;
      break;
    }
  }
#if PAVONIS_DEBUG_LOG && !PAVONIS_REMOTE
  hpRawFixture=fixture;
#endif
  hpIdentified=(hp || fixture) && (w[83]&0xd000)==0x5000;
}
bool hpLayout() {
  using namespace vfs::volume;
  Device dev; Layout layout;
  if (fs::block::ata_device(0,dev)!=vfs::Status::Ok ||
      discover(dev,false,layout)!=vfs::Status::Ok || layout.count!=2) return false;
  const auto& p=layout.partitions[0]; const auto& q=layout.partitions[1];
  return p.index==1 && p.start==2048 && p.type==0x83 && p.sectors==HpStart-2048 &&
         q.index==2 && q.start==HpStart && q.type==0x83 && q.sectors==HpEnd-HpStart;
}
#if PAVONIS_DEBUG_LOG && !PAVONIS_REMOTE
bool hpRaw(u8* bytes) {
  // Explicit one-shot preparation marker from the maintenance environment.
  // Require the complete test range (including both sentinels) to be blank
  // or already contain the entire test pattern. Never resume a partial write.
  constexpr char marker[]="PAVO-RAW-36801d74b8454b93a92f39c96308216a";
  for (u32 i=0;i<512;i++) if (bytes[i]!=(i<sizeof(marker)?marker[i]:0)) return false;
  if (disk_read(0,HpStart+1,16,bytes)!=16) return false;
  for (u32 i=0;i<8192;i++) if (bytes[i]) return false;
  const u32 starts[]={17,23,40}, counts[]={1,10,128};
  bool blank=true,complete=true;
  for (unsigned part=0;part<3;part++) {
    const u32 n=counts[part];
    if (disk_read(0,HpStart+starts[part]-1,1,bytes)!=1 ||
        disk_read(0,HpStart+starts[part],n,bytes+512)!=n ||
        disk_read(0,HpStart+starts[part]+n,1,bytes+(n+1)*512)!=1) return false;
    for (u32 i=0;i<512;i++) if (bytes[i] || bytes[(n+1)*512+i]) return false;
    for (u32 i=0;i<n*512;i++) {
      const u8 v=bytes[512+i];
      if (v) blank=false;
      if (v!=(u8)(i*37+(i>>9)+part+1)) complete=false;
    }
  }
  if (complete) { pr_debug("HP RAW cold read PASS\n"); return true; }
  if (!blank) return false;
  hpAllowed=true;
  for (unsigned part=0;part<3;part++) {
    for (u32 i=0;i<counts[part]*512;i++) bytes[i]=(u8)(i*37+(i>>9)+part+1);
    if (disk_write(0,HpStart+starts[part],counts[part],bytes)!=counts[part]) return false;
  }
  if (!disk_flush(0)) return false;
  pr_debug("HP RAW flushed; cold read required\n");
  return true;
}
#endif
void hpCheck(u8* bytes) {
  Disk& disk=disks[0];
  if(!disk.present) { hpIssue=HpIssue::Missing; pr_debug("HP disk missing\n"); return; }
  hpIssue=HpIssue::Layout;
  if(!hpIdentified || !disk.extended || disk.sectors!=1000215216ull ||
     !streq(disk.model,"P3-512") || !hpLayout()) {
    pr_debug("HP rejected identity or layout\n"); return;
  }
  if(disk_read(0,0,1,bytes)!=1) {
    hpIssue=HpIssue::Io; pr_debug("HP disk read failed\n"); return;
  }
  if(bytes[446]!=128 || bytes[462]!=0) { pr_debug("HP invalid MBR flags\n"); return; }
  if(disk_read(0,HpStart,4,bytes)!=4) { hpIssue=HpIssue::Io; pr_debug("HP P2 read failed\n"); return; }
  hpIssue=HpIssue::Identity;
  if (bytes[1080]!=0x53 || bytes[1081]!=0xef) {
#if PAVONIS_DEBUG_LOG && !PAVONIS_REMOTE
    if (hpRawFixture && !hpRaw(bytes)) {
      if (hpAllowed) {
        hpFault=true;
      }
      pr_debug("HP RAW not prepared or incomplete\n");
    }
#endif
    hpAllowed=false; return;
  }
  // Check the ext2 identity before opening the write gate. The VFS also
  // validates the complete filesystem, clean state, label and UUID.
  const char* hex="0123456789abcdef";
  for (unsigned i=0;i<16;i++) {
    const u8 x=bytes[1128+i];
    if (hex[x>>4]!=PAVONIS_EXT2_UUID[2*i] || hex[x&15]!=PAVONIS_EXT2_UUID[2*i+1]) {
      pr_debug("HP P2 UUID mismatch\n"); return;
    }
  }
  if(!pavonis_data_label(bytes+1144)) { hpIssue=HpIssue::Label; pr_debug("HP P2 invalid label\n"); return; }
  if(bytes[1082]!=1 || bytes[1083]) { hpIssue=HpIssue::Dirty; pr_debug("HP P2 unclean\n"); return; }
  hpAllowed=true;
  if (!disk_flush(0)) { hpIssue=HpIssue::Io; pr_debug("HP flush failed\n"); hpAllowed=false; return; }
  hpMountedCandidate=true;
  pr_debug("HP P3-512 P2 [2097152,4194304) flush confirmed\n");
}
}
HpIssue disk_hp_issue() { return hpIssue; }
void disk_hp_init() {
  hpIssue=HpIssue::Memory;
  disk_init();
  auto* bytes=static_cast<u8*>(kmalloc(HpBufferSectors*512));
  if (bytes) hpCheck(bytes);
  kfree(bytes);
  if (!hpMountedCandidate) pr_debug("HP workspace disabled\n");
}
bool disk_hp_ready() { return hpMountedCandidate && hpAllowed && !hpFault; }
bool disk_hp_safe() { return !hpFault; }
