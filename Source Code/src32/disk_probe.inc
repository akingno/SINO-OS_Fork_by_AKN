// Development only. No ATA port access until both compatibility channels
// have been established. PCI mechanism 1 is only used to read configuration.
namespace {
void field(const char* name,u32 value) { pr_debug(name); pr_debug_hex(value); }
u32 digest(const u8* p,u32 size) {
  u32 h=2166136261u;
  while (size--) h=(h^*p++)*16777619u;
  return h;
}
u32 pciRead(u32 bdf,u32 reg) {
  sync::IrqGuard guard;
  u32 old,data,addr=0x80000000u|(bdf<<8)|reg;
  __asm__ volatile("inl %%dx,%%eax":"=a"(old):"d"(0xcf8));
  __asm__ volatile("outl %%eax,%%dx"::"a"(addr),"d"(0xcf8));
  __asm__ volatile("inl %%dx,%%eax":"=a"(data):"d"(0xcfc));
  __asm__ volatile("outl %%eax,%%dx"::"a"(old),"d"(0xcf8));
  return data;
}
bool legacy_controller() {
  // HP ICH9M 00:1f.2; PIIX3 00:01.1 on the private pc test machine.
  u32 bdf=0xfa;
  if (pciRead(bdf,0)==~0u && pciRead(9,0)==0x70108086) bdf=9;
  const u32 id=pciRead(bdf,0),type=pciRead(bdf,8),cmd=pciRead(bdf,4);
  field("PCI bdf=",bdf); field(" id=",id); field(" class-rev=",type);
  field(" command-status=",cmd); field(" irq=",pciRead(bdf,0x3c)); pr_debug("\n");
  pr_debug("PCI BAR");
  for (u32 i=0;i<6;i++) field(" ",pciRead(bdf,16+4*i));
  pr_debug("\n");
  if ((id&65535)!=0x8086 || type>>16!=0x0101 || !(cmd&1) || (type&0x500)) {
    pr_debug("PCI skip PIO\n"); return false;
  }
  pr_debug("PCI IDE compatibility 1f0/3f6 IRQ14 170/376 IRQ15\n");
  return true;
}
#if PAVONIS_PROBE
bool sample(const fs::block::Volume& v, u32 lba,u32 length,u8* a,u8* b) {
  using vfs::Status;
  const u64 start=u64(lba)*512;
  const u32 before=ticks, cmds=disk_wait_stats[0], irqs=disk_wait_stats[1];
  const auto r=v.read(start,a,length);
  field("READ lba=",lba); field(" bytes=",r.bytes); field(" status=",(u32)r.status);
  if (r.status!=Status::Ok || r.bytes!=length) { pr_debug("\n"); return false; }
  field(" fnv=",digest(a,length));
  for (u32 i=0;i<length;i+=512) {
    const auto one=v.read(start+i,b,512);
    if (one.status!=Status::Ok || one.bytes!=512) return false;
    for (unsigned j=0;j<512;j++) if (a[i+j]!=b[j]) return false;
  }
  field(" cmds=",disk_wait_stats[0]-cmds); field(" irq=",disk_wait_stats[1]-irqs);
  field(" ticks=",ticks-before); pr_debug("\n");
  return true;
}
bool probe_reads(u32 slot,u8* a,u8* b) {
  using namespace fs::block;
  Device dev;
  Volume v;
  if (ata_device(slot,dev)!=Status::Ok || !dev.readonly ||
      Volume::create(dev,0,dev.sectors,false,VolumePurpose::Fixture,v)!=Status::Ok ||
      !v.readonly()) return false;
  const u32 n=(u32)dev.sectors, before=disk_wait_stats[0];
  if (v.read(u64(n)*512,a,512).status!=Status::Invalid ||
      v.read(u64(n-1)*512,a,1024).status!=Status::Invalid ||
      v.read(~0ull-1,a,512).status!=Status::FileTooLarge ||
      v.write(0,a,512).status!=Status::ReadOnly || v.flush()!=Status::ReadOnly ||
      before!=disk_wait_stats[0]) return false;
  pr_debug("PROBE range and readonly PASS\n");
  if (!sample(v,0,1024,a,b)) return false;
  const u32 first=a[454]|(u32(a[455])<<8)|(u32(a[456])<<16)|(u32(a[457])<<24);
  field("MBR signature=",a[510]|(a[511]<<8)); field(" p1=",first); pr_debug("\n");
  if (a[510]==0x55 && a[511]==0xaa && first && first<n && !sample(v,first,512,a,b)) return false;
  if (!sample(v,0xfffffff,1024,a,b) || !sample(v,n-128,65536,a,b)) return false;
  const auto r=v.read(1,b,65536);
  if (r.status!=Status::Ok || r.bytes!=65536) return false;
  for (u32 i=0;i<=128;i++) {
    const auto one=v.read(u64(i)*512,a,512);
    if (one.status!=Status::Ok || one.bytes!=512) return false;
    for (u32 j=0;j<512;j++) {
      const u32 k=i*512+j-1;
      if (k<65536 && b[k]!=a[j]) return false;
    }
  }
  return true;
}
#endif
}
#if PAVONIS_PROBE
void disk_probe() {
  disk_init();
  for (int d=0;d<4;d++) {
    auto& disk=disks[d];
    if (!disk.present) continue;
    field("ATA slot=",d); field(" high=",disk.sectors>>32); field(" sectors=",disk.sectors);
    field(" lba48=",disk.extended); pr_debug(" model="); pr_debug(disk.model); pr_debug("\n");
    if (disk.sectors!=1000215216ull || !disk.extended) continue;
    auto* buf=static_cast<u8*>(kmalloc(131072));
    const bool ok=buf && probe_reads(d,buf,buf+65536);
    kfree(buf);
    pr_debug(ok?"PROBE reads PASS\n":"PROBE reads FAIL\n");
  }
}
#endif
