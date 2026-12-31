/* One outstanding PIO command per channel. IRQ only acknowledges and wakes. */
#include "disk.h"
#if !PAVONIS_RAM_ONLY || PAVONIS_PROBE || PAVONIS_HP
#if defined(PAVONIS_SHELL_BRIDGE) || PAVONIS_PROBE || PAVONIS_HP
#include "fs/block_device.h"
#include "mm/kmalloc.h"
#endif
#include "api.h"
#include "sync/mutex.h"
#include "sync/irq.h"
#include "task/kernel_wait.h"
#include "klog.h"
#ifdef PAVONIS_SHELL_BRIDGE
DiskReadStats disk_reads[4];
#endif
namespace {
constexpr u32 IdentifyTicks = 500, CommandTicks = 3000, ResetTicks = 1000;
#if !PAVONIS_PROBE
constexpr u32 FlushTicks = 6000;
#endif
struct Channel {
  sync::Mutex mutex;
  task::WaitQueue completion;
  bool active, failed;
#ifdef PAVONIS_SHELL_BRIDGE
  DiskReadStats* reading;
#endif
};
Channel channels[2];
#ifdef PAVONIS_SHELL_BRIDGE
u32 testDelay, testDrop;
int delayedDevice;
u32 fixtureMode;
bool suppressNext;
#endif
u16 port(int d) { return d < 2 ? 0x1f0 : 0x170; }
u16 control(int d) { return d < 2 ? 0x3f6 : 0x376; }
void delay(int d) { for (u32 i = 0; i < 4; ++i) (void)inb(control(d)); }
bool shortWait(int d, bool data, u32 deadline, bool checkError = true) {
  task::WaitQueue polling{};
  u32 polls = 0;
  for (;;) {
    const u8 s = inb(control(d));
    if (!s || s == 255) return false;
    if (!(s & 128)) {
      if (checkError && (s & 0x21)) return false;
      if (data ? (s & 8) : !(s & 8)) return true;
    }
    if ((i32)(ticks - deadline) >= 0) { return false; }
    if (++polls == 64) { polling.wait(polling.epoch(), ticks + 1, true); polls = 0; }
  }
}
void select(int d, u32 lba) {
  outb(port(d) + 6, (u8)(0xe0 | ((d & 1) << 4) | ((lba >> 24) & 15)));
  delay(d);
}
void quarantine(int d) {
  auto& ch = channels[d / 2];
  ch.active = false;
#ifdef PAVONIS_SHELL_BRIDGE
  ch.reading = nullptr;
#endif
  // A failed command is never retried. Drain an idle completion, otherwise
  // stop the whole channel: no subsequent command can overlap its data phase.
  const u8 status = inb(port(d) + 7);
  if (!(status & (128 | 8))) return;
  // SRST resets both devices, even if one was not selected.
  disks[d & ~1].readGroup = disks[d | 1].readGroup = 0;
  outb(control(d), 6); // nIEN + SRST, retain channel ownership throughout reset.
  task::WaitQueue reset{};
  reset.wait(reset.epoch(), ticks + 1, true);
  outb(control(d), 2); delay(d);
  const u32 deadline = ticks + ResetTicks;
  while ((i32)(ticks - deadline) < 0) {
    const u8 after = inb(control(d));
    if (!(after & (128 | 8))) {
#ifdef PAVONIS_SHELL_BRIDGE
      if (testDrop == 2) break;
#endif
      (void)inb(port(d) + 7); outb(control(d), 0); return;
    }
    reset.wait(reset.epoch(), ticks + 1, true);
  }
  ch.failed = true;
  outb(control(d), 2); // nIEN; channel stays unavailable until a cold boot.
  disks[(d / 2) * 2].present = disks[(d / 2) * 2 + 1].present = 0;
  KLOG_ERROR("ATA","channel stopped after incomplete command","drive",d);
}
bool waitIrq(int d, u32 epoch, bool data, u32 deadline) {
  auto& ch = channels[d / 2];
#ifdef PAVONIS_SHELL_BRIDGE
  // Delay only the selected private disk. Executable loads also issue ATA reads.
  if (testDelay && d == delayedDevice) {
    const u32 delayUntil = ticks + testDelay; testDelay = 0;
    task::WaitQueue delayed{};
    pr_debug("ATA test delayed wait\n");
    delayed.wait(delayed.epoch(), delayUntil, true);
  }
#endif
#ifdef PAVONIS_SHELL_BRIDGE
  if (testDrop || (d == 1 && fixtureMode == 2)) { deadline = ticks + 10; }
#endif
  for (;;) {
    const u32 observed = ch.completion.epoch();
    const u8 status = inb(control(d));
    if (observed != epoch && !(status & 128)) {
      if (status && status != 255 && !(status & 0x21) && (data ? !!(status & 8) : !(status & 8))) return true;
      return false;
    }
    if ((i32)(ticks - deadline) >= 0) { return false; }
#ifdef PAVONIS_SHELL_BRIDGE
    const u32 before = ch.completion.sleeps();
#endif
    ch.completion.wait(observed, deadline, true);
#ifdef PAVONIS_SHELL_BRIDGE
    if (ch.reading) ch.reading->sleeps += ch.completion.sleeps() - before;
#endif
  }
}
u32 issue(int d, u8 command) {
  sync::IrqGuard guard;
  auto& ch = channels[d / 2];
  (void)inb(port(d) + 7); // acknowledge only an already idle old command
  const u32 epoch = ch.completion.epoch();
  ch.active = true; outb(port(d) + 7, command); delay(d); return epoch;
}
// Called with the channel locked. An idle ABRT leaves ordinary PIO usable.
[[maybe_unused]] bool setMultiple(int d, u8 group) {
  disks[d].readGroup = 0;
  const u32 deadline = ticks + CommandTicks;
  select(d, 0);
  if (!shortWait(d, false, deadline, false)) { quarantine(d); return false; }
  outb(port(d) + 2, group);
  const u32 epoch = issue(d, 0xc6);
  if (!waitIrq(d, epoch, false, deadline)) { quarantine(d); return false; }
  channels[d / 2].active = false;
  disks[d].readGroup = group;
  return true;
}
}
Disk disks[4];
extern "C" u32 disk_wait_stats[4];
#ifdef PAVONIS_SHELL_BRIDGE
extern "C" { u32 disk_io_counts[3]; } // read sectors, write sectors, flush attempts; private observation
#endif
u32 disk_wait_stats[4]; // commands, IRQs, completed, errors; private inspection
void disk_irq(u32 irq) {
  const int index = irq == 14 ? 0 : 1;
  auto& ch = channels[index];
  const u8 status = inb(index ? 0x177 : 0x1f7);
#ifdef PAVONIS_SHELL_BRIDGE
  if (ch.active && ch.reading && (status & 0xa9) == 8) ++ch.reading->ready;
#else
  (void)status;
#endif
  ++disk_wait_stats[1];
  if (ch.active) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (testDrop) return;
    if (suppressNext && ch.reading == &disk_reads[1]) { suppressNext = false; return; }
#endif
    ch.completion.notifyAll();
  }
}
#ifdef PAVONIS_SHELL_BRIDGE
int disk_test(u32 mode, u32 duration) {
  if (mode == 4 && duration < 4) {
    // QEMU rejects a non-power-of-two group. Exercise the real ABRT path.
    const int d = (int)duration;
    sync::Lock lock(channels[d / 2].mutex, false);
    if (!lock || !disks[d].present || !disks[d].readGroup) return S_INVALID;
    if (setMultiple(d, 3)) { disks[d].readGroup = 0; return S_IO; }
    return disks[d].present && !disks[d].readGroup ? 0 : S_IO;
  }
  if (duration > 500) return S_INVALID;
  if (!mode || mode==5) { delayedDevice = mode==5 ? 1 : 0; testDelay = duration; return S_OK; }
  if (mode > 3) return S_INVALID;
  if (mode == 3) { testDrop = 0; return 0; }
  testDrop = mode;
  u8 sector[512];
  int device = duration == 3 ? 3 : 0;
  while (device < 3 && !disks[device].present) { ++device; }
  const int result = disk_read(device, 0, 1, sector);
  testDrop = 0;
  return result ? 0 : S_IO;
}
#endif
#ifdef PAVONIS_SHELL_BRIDGE
// Private raw fixture on IDE 1. Return only the confirmed prefix hash and counters.
bool disk_sample(u32 offset, u32 bytes, u32 mode, u32* report) {
  using namespace fs::block;
  Device dev;
  Volume volume;
  if (mode > 2 || !bytes || bytes > MaxTransferBytes || ata_device(1, dev) != Status::Ok ||
      dev.sectors != 1024 || Volume::create(dev, 0, dev.sectors, true, VolumePurpose::Fixture, volume) != Status::Ok)
    return false;
  auto* buffer = static_cast<u8*>(kmalloc(bytes));
  if (!buffer) return false;
  auto before = disk_reads[1];
  fixtureMode = mode;
  auto result = volume.read(offset, buffer, bytes);
  fixtureMode = 0;
  suppressNext = false;
  u32 hash = 2166136261u;
  for (u32 i = 0; i < result.bytes; ++i) hash = (hash ^ buffer[i]) * 16777619u;
  kfree(buffer);
  report[0] = result.status == Status::Ok ? 0 : result.status == Status::Io ? 1 :
              result.status == Status::Invalid ? 2 : 3;
  report[1] = result.bytes;
  report[2] = hash;
  report[3] = disk_reads[1].commands - before.commands;
  report[4] = disk_reads[1].sectors - before.sectors;
  report[5] = disk_reads[1].ready - before.ready;
  report[6] = disk_reads[1].sleeps - before.sleeps;
  return true;
}
#endif
#if PAVONIS_PROBE || PAVONIS_HP
#include "disk_probe.inc"
#endif
#if PAVONIS_HP
#include "disk_hp.inc"
#endif
void disk_init(void) {
#if PAVONIS_PROBE || PAVONIS_HP
  if (!legacy_controller()) return;
#endif
  outb(0x21, inb(0x21) & (u8)~4u);
  outb(0xa1, inb(0xa1) & (u8)~0xc0u);
  outb(0x3f6, 0); outb(0x376, 0);
  for (int d = 0; d < 4; ++d) {
    auto& ch = channels[d / 2];
    sync::Lock lock(ch.mutex, false);
    if (!lock || ch.failed) continue;
    const u16 p = port(d);
    disks[d] = {};
    outb(p + 6, (u8)(0xa0 | ((d & 1) << 4))); delay(d);
    if (!inb(control(d)) || inb(control(d)) == 255) continue;
    outb(p + 2, 0); outb(p + 3, 0); outb(p + 4, 0); outb(p + 5, 0);
    const u32 deadline = ticks + IdentifyTicks, epoch = issue(d, 0xec);
    if (!waitIrq(d, epoch, true, deadline)) {
#if PAVONIS_PROBE
      field("IDENTIFY failed slot=",d);
      field(" signature=",inb(p+4) | (inb(p+5)<<8));
      field(" status=",inb(control(d))); pr_debug("\n");
#endif
      quarantine(d); continue;
    }
    u16 words[256]; u16* to = words; u32 count = 256;
    __asm__ volatile("rep insw" : "+D"(to), "+c"(count) : "d"(p) : "memory");
    delay(d); ch.active = false;
    if (!shortWait(d, false, deadline)) { quarantine(d); continue; }
    u64 sectors = ata::identify(words, disks[d].extended, disks[d].unsupported_sector);
    if (!sectors) continue;
    disks[d].present = 1; disks[d].sectors = sectors;
#if PAVONIS_HP
    if (!d) hpIdentity(words);
#elif PAVONIS_PROBE
    field("IDENTIFY slot=",d); field(" flush=", (words[83]>>12)&3);
    field(" serial-fnv=",digest(reinterpret_cast<const u8*>(words+10),20)); pr_debug("\n");
#else
    const u8 group = ata::read_group(words);
    if (group) setMultiple(d, group);
#endif
    for (int i = 0; i < 20; ++i) {
      disks[d].model[i * 2] = (char)(words[27 + i] >> 8);
      disks[d].model[i * 2 + 1] = (char)words[27 + i];
    }
    disks[d].model[40] = 0;
    for (int i = 39; i >= 0 && disks[d].model[i] == ' '; --i) disks[d].model[i] = 0;
  }
}
static u32 transfer(int d, u64 lba, u8* buffer, bool write, bool ext, u32 sectors) {
#if PAVONIS_PROBE
  if (write) return 0;
#elif PAVONIS_HP
  if (write && (!hpAllowed || d || lba<HpStart || lba>=HpEnd)) return 0;
#endif
  if (d < 0 || d >= 4) return 0;
  auto& ch = channels[d / 2];
  sync::Lock lock(ch.mutex, false);
  if (!lock || ch.failed || !disks[d].present || lba >= disks[d].sectors) return 0;
#if PAVONIS_HP
  if (!d && hpFault) return 0;
#endif
  ++disk_wait_stats[0];
  const u32 deadline = ticks + CommandTicks;
  select(d, ext ? 0 : (u32)lba);
  if (!shortWait(d, false, deadline, false)) {
#if PAVONIS_HP
    if (!d) hpFault=true;
#endif
    quarantine(d); ++disk_wait_stats[3]; return 0;
  }
  const u16 p = port(d);
  if (ext) {
    // Write high bytes before the low register bank.
    outb(p + 2, 0); outb(p + 3, (u8)(lba >> 24));
    outb(p + 4, (u8)(lba >> 32)); outb(p + 5, (u8)(lba >> 40));
  }
  outb(p + 2, (u8)sectors); outb(p + 3, (u8)lba); outb(p + 4, (u8)(lba >> 8)); outb(p + 5, (u8)(lba >> 16));
#ifdef PAVONIS_SHELL_BRIDGE
  if (write) ++disk_io_counts[1];
  else { ch.reading = &disk_reads[d]; ++ch.reading->commands; }
#endif
  const u8 group = disks[d].readGroup;
  const u32 epoch = issue(d, write ? (ext ? 0x34 : 0x30) : ata::read_command(ext, group));
  u32 done = 0;
  if (write) {
    if (shortWait(d, true, deadline)) {
      u32 count = 256;
      const u8* from = buffer;
      __asm__ volatile("rep outsw" : "+S"(from), "+c"(count) : "d"(p) : "memory");
      delay(d);
      if (waitIrq(d, epoch, false, deadline)) done = 1;
    }
  } else {
    // Each DRQ covers one group (one sector in ordinary mode).
    // Capture the next epoch before draining DRQ: IRQ can precede waitIrq().
    u32 phase = epoch;
    while (done < sectors && (i32)(ticks - deadline) < 0 &&
           waitIrq(d, phase, true, deadline)) {
      phase = ch.completion.epoch();
#ifdef PAVONIS_SHELL_BRIDGE
      if (d == 1 && fixtureMode == 2 && !done) suppressNext = true;
#endif
      const u32 remaining = sectors - done;
      const u32 batch = group ? (remaining < group ? remaining : group) : 1;
      u32 words = batch * (ata::SectorBytes / 2);
      __asm__ volatile("rep insw" : "+D"(buffer), "+c"(words) : "d"(p) : "memory");
#ifdef PAVONIS_SHELL_BRIDGE
      disk_io_counts[0] += batch; disk_reads[d].sectors += batch;
      if (d == 1 && fixtureMode == 1 && !done) {
        task::WaitQueue pause{};
        pause.wait(pause.epoch(), ticks + 3, true);
      }
#endif
      delay(d);
      // Never count a partially confirmed group, even after copying it.
      if (batch == remaining && !shortWait(d, false, deadline)) break;
      done += batch;
    }
  }
  ch.active = false;
#ifdef PAVONIS_SHELL_BRIDGE
  ch.reading = nullptr;
#endif
  if (done != sectors) {
#if PAVONIS_HP
    if (!d) hpFault=true;
#endif
    quarantine(d); ++disk_wait_stats[3]; }
  else ++disk_wait_stats[2];
  return done;
}
static u32 request(int d, u64 first, u32 count, u8* data, bool write) {
  if (d < 0 || d >= 4 || !data || !disks[d].present) return 0;
  auto mode = ata::address(disks[d].sectors, disks[d].extended, first, count);
  if (mode == ata::Address::Invalid) return 0;
  const bool ext = mode == ata::Address::Extended;
#if PAVONIS_HP
  if (write && (d || !hpAllowed || first<HpStart || first>=HpEnd || count>HpEnd-first)) return 0;
#endif
  if (!write) return transfer(d, first, data, false, ext, count);
  u32 done = 0;
  while (done < count && transfer(d, first + done, data + done * ata::SectorBytes,
                                  true, ext, 1)) ++done;
  return done;
}
u32 disk_read(int d, u64 first, u32 count, u8* to) { return request(d, first, count, to, false); }
u32 disk_write(int d, u64 first, u32 count, const u8* from) { return request(d, first, count, (u8*)from, true); }
int disk_flush(int d) {
#if PAVONIS_HP
  if (d || !hpAllowed) return 0;
#endif
#if PAVONIS_PROBE
  (void)d; return 0;
#else
  if (d < 0 || d >= 4) return 0;
  auto& ch = channels[d / 2];
  sync::Lock lock(ch.mutex, false);
  if (!lock || ch.failed || !disks[d].present) return 0;
  ++disk_wait_stats[0];
#if PAVONIS_HP
  if (hpFault) return 0;
  hpFault=true; // Cleared only by a confirmed completion under the channel lock.
#endif
  const u32 deadline = ticks + FlushTicks;
  select(d, 0);
  if (!shortWait(d, false, deadline, false)) { quarantine(d); ++disk_wait_stats[3]; return 0; }
#ifdef PAVONIS_SHELL_BRIDGE
  ++disk_io_counts[2];
#endif
  const u32 epoch = issue(d, 0xe7);
  const bool ok = waitIrq(d, epoch, false, deadline);
  ch.active = false;
#ifdef PAVONIS_SHELL_BRIDGE
  ch.reading = nullptr;
#endif
  if (!ok) { quarantine(d); ++disk_wait_stats[3]; } else { ++disk_wait_stats[2]; }
#if PAVONIS_HP
  if (ok) hpFault=false;
#endif
  return ok;
#endif
}
#endif
