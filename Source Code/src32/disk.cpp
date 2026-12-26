/* One outstanding PIO command per channel. IRQ only acknowledges and wakes. */
#include "disk.h"
#include "api.h"
#include "sync/mutex.h"
#include "sync/irq.h"
#include "task/kernel_wait.h"
#include "klog.h"
namespace {
constexpr u32 IdentifyTicks = 500, CommandTicks = 3000, FlushTicks = 6000, ResetTicks = 1000;
struct Channel {
  sync::Mutex mutex;
  task::WaitQueue completion;
  bool active, failed;
};
Channel channels[2];
#ifdef SINO_SHELL_BRIDGE
u32 testDelay, testDrop;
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
  // A failed command is never retried. Drain an idle completion, otherwise
  // stop the whole channel: no subsequent command can overlap its data phase.
  const u8 status = inb(port(d) + 7);
  if (!(status & (128 | 8))) return;
  outb(control(d), 6); // nIEN + SRST, retain channel ownership throughout reset.
  task::WaitQueue reset{};
  reset.wait(reset.epoch(), ticks + 1, true);
  outb(control(d), 2); delay(d);
  const u32 deadline = ticks + ResetTicks;
  while ((i32)(ticks - deadline) < 0) {
    const u8 after = inb(control(d));
    if (!(after & (128 | 8))) {
#ifdef SINO_SHELL_BRIDGE
      if (testDrop == 2) break;
#endif
      (void)inb(port(d) + 7); outb(control(d), 0); return;
    }
    reset.wait(reset.epoch(), ticks + 1, true);
  }
  ch.failed = true;
  outb(control(d), 2); // nIEN; channel stays unavailable until a cold boot.
  disks[(d / 2) * 2].present = disks[(d / 2) * 2 + 1].present = 0;
  pr_debug("ATA channel stopped after incomplete command\n");
}
bool waitIrq(int d, u32 epoch, bool data, u32 deadline) {
  auto& ch = channels[d / 2];
#ifdef SINO_SHELL_BRIDGE
  // Delay the private data disk only. Program loads now issue real ATA reads.
  if (testDelay && d == 0) {
    const u32 delayUntil = ticks + testDelay; testDelay = 0;
    task::WaitQueue delayed{};
    pr_debug("ATA test delayed wait\n");
    delayed.wait(delayed.epoch(), delayUntil, true);
  }
#endif
#ifdef SINO_SHELL_BRIDGE
  if (testDrop) { deadline = ticks + 10; }
#endif
  for (;;) {
    const u32 observed = ch.completion.epoch();
    const u8 status = inb(control(d));
    if (observed != epoch && !(status & 128)) {
      if (status && status != 255 && !(status & 0x21) && (data ? !!(status & 8) : !(status & 8))) return true;
      return false;
    }
    if ((i32)(ticks - deadline) >= 0) { return false; }
    ch.completion.wait(observed, deadline, true);
  }
}
u32 issue(int d, u8 command) {
  sync::IrqGuard guard;
  auto& ch = channels[d / 2];
  (void)inb(port(d) + 7); // acknowledge only an already idle old command
  const u32 epoch = ch.completion.epoch();
  ch.active = true; outb(port(d) + 7, command); delay(d); return epoch;
}
}
Disk disks[4];
extern "C" u32 disk_wait_stats[4];
#ifdef SINO_SHELL_BRIDGE
extern "C" { u32 disk_io_counts[3]; } // read sectors, write sectors, flush attempts; private observation
#endif
u32 disk_wait_stats[4]; // commands, IRQs, completed, errors; private inspection
void disk_irq(u32 irq) {
  const int index = irq == 14 ? 0 : 1;
  auto& ch = channels[index];
  (void)inb(index ? 0x177 : 0x1f7);
  ++disk_wait_stats[1];
  if (ch.active) {
#ifdef SINO_SHELL_BRIDGE
    if (testDrop) return;
#endif
    ch.completion.notifyAll();
  }
}
#ifdef SINO_SHELL_BRIDGE
int disk_test(u32 mode, u32 duration) {
  if (mode > 3 || duration > 500) return S_INVALID;
  if (!mode) { testDelay = duration; return 0; }
  if (mode == 3) { testDrop = 0; return 0; }
  testDrop = mode;
  u8 sector[512];
  int device = 0;
  while (device < 3 && !disks[device].present) { ++device; }
  const int result = disk_read(device, 0, 1, sector);
  testDrop = 0;
  return result ? 0 : S_IO;
}
#endif
void disk_init(void) {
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
    if (!waitIrq(d, epoch, true, deadline)) { quarantine(d); continue; }
    u16 words[256]; u16* to = words; u32 count = 256;
    __asm__ volatile("rep insw" : "+D"(to), "+c"(count) : "d"(p) : "memory");
    delay(d); ch.active = false;
    if (!shortWait(d, false, deadline)) { quarantine(d); continue; }
    u64 sectors = ata::identify(words, disks[d].extended, disks[d].unsupported_sector);
    if (!sectors) continue;
    disks[d].present = 1; disks[d].sectors = sectors;
    for (int i = 0; i < 20; ++i) {
      disks[d].model[i * 2] = (char)(words[27 + i] >> 8);
      disks[d].model[i * 2 + 1] = (char)words[27 + i];
    }
    disks[d].model[40] = 0;
    for (int i = 39; i >= 0 && disks[d].model[i] == ' '; --i) disks[d].model[i] = 0;
  }
}
static int transfer(int d, u64 lba, u8* buffer, bool write, bool ext) {
  if (d < 0 || d >= 4) return 0;
  auto& ch = channels[d / 2];
  sync::Lock lock(ch.mutex, false);
  if (!lock || ch.failed || !disks[d].present || lba >= disks[d].sectors) return 0;
  ++disk_wait_stats[0];
  const u32 deadline = ticks + CommandTicks;
  select(d, ext ? 0 : (u32)lba);
  if (!shortWait(d, false, deadline, false)) { quarantine(d); ++disk_wait_stats[3]; return 0; }
  const u16 p = port(d);
  if (ext) {
    // Write high bytes before the low register bank.
    outb(p + 2, 0); outb(p + 3, (u8)(lba >> 24));
    outb(p + 4, (u8)(lba >> 32)); outb(p + 5, (u8)(lba >> 40));
  }
  outb(p + 2, 1); outb(p + 3, (u8)lba); outb(p + 4, (u8)(lba >> 8)); outb(p + 5, (u8)(lba >> 16));
#ifdef SINO_SHELL_BRIDGE
  ++disk_io_counts[write?1:0];
#endif
  const u32 epoch = issue(d, ext ? (write ? 0x34 : 0x24) : (write ? 0x30 : 0x20));
  if (write ? !shortWait(d, true, deadline) : !waitIrq(d, epoch, true, deadline)) {
    quarantine(d); ++disk_wait_stats[3]; return 0;
  }
  u32 count = 256;
  if (write) {
    const u8* from = buffer;
    __asm__ volatile("rep outsw" : "+S"(from), "+c"(count) : "d"(p) : "memory");
  } else __asm__ volatile("rep insw" : "+D"(buffer), "+c"(count) : "d"(p) : "memory");
  delay(d);
  const bool ok = write ? waitIrq(d, epoch, false, deadline) : shortWait(d, false, deadline);
  ch.active = false;
  if (!ok) { quarantine(d); ++disk_wait_stats[3]; return 0; }
  ++disk_wait_stats[2]; return 1;
}
static u32 request(int d, u64 first, u32 count, u8* data, bool write) {
  if (d < 0 || d >= 4 || !data || !disks[d].present) return 0;
  auto mode = ata::address(disks[d].sectors, disks[d].extended, first, count);
  if (mode == ata::Address::Invalid) return 0;
  u32 done = 0;
  while (done < count && transfer(d, first + done, data + done * ata::SectorBytes,
                                  write, mode == ata::Address::Extended)) ++done;
  return done;
}
u32 disk_read(int d, u64 first, u32 count, u8* to) { return request(d, first, count, to, false); }
u32 disk_write(int d, u64 first, u32 count, const u8* from) { return request(d, first, count, (u8*)from, true); }
int disk_flush(int d) {
  if (d < 0 || d >= 4) return 0;
  auto& ch = channels[d / 2];
  sync::Lock lock(ch.mutex, false);
  if (!lock || ch.failed || !disks[d].present) return 0;
  ++disk_wait_stats[0];
  const u32 deadline = ticks + FlushTicks;
  select(d, 0);
  if (!shortWait(d, false, deadline, false)) { quarantine(d); ++disk_wait_stats[3]; return 0; }
#ifdef SINO_SHELL_BRIDGE
  ++disk_io_counts[2];
#endif
  const u32 epoch = issue(d, 0xe7);
  const bool ok = waitIrq(d, epoch, false, deadline);
  ch.active = false;
  if (!ok) { quarantine(d); ++disk_wait_stats[3]; } else { ++disk_wait_stats[2]; }
  return ok;
}
