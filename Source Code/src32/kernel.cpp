#include "klog.h"
#include "product-version.h"
#include "serial_log.h"
#include "rtc.h"
#include "kernel.h"
#include "lib/kstring.h"
#include "pit.h"
#include "mm/page_cache.h"
#include "mm/page.h"
#include "mm/paging.h"
#include "mm/kmap.h"
#include "mm/kmalloc.h"
#include "mm/slab.h"
#include "mm/vma.h"
#include "mm/address_space.h"
#include "mm/range.h"
#include "disk.h"
#include "task/task.h"
#include "task/schedule.h"
#include "work.h"
#include "sync/irq.h"
#include "sync/mutex.h"
#include "task/kernel_wait.h"
#include "vfs/reclaim.h"
#include "keyboard.h"
#include "fs/ext2/mount.h"
#include "fs/ext2/startup.h"
#include "panic.h"
#include "console.h"
#include "terminal.h"

volatile u32 ticks, keyboard_irqs;
static volatile u32 tickHigh;
u64 kernel_ticks64(void) {
  sync::IrqGuard guard;
  return pit::combine(ticks,tickHigh);
}
u32 fault_resume, fault_expected, fault_count;
static KeyboardQueue keyboard;
typedef struct PACKED {
  u16 low, selector;
  u8 zero, flags;
  u16 high;
} Gate;
typedef struct PACKED {
  u16 limit;
  u32 base;
} TablePointer;
static Gate idt[256];
extern "C" void* isr_table[256];
static bool ps2_write(u16 port, u8 value) {
  for (u32 n = 0; n < 100000; n++)
    if (!(inb(0x64) & 2)) {
      outb(port, value);
      return true;
    }
  KLOG_WARNING("ps2","input-timeout","port",port);
  return false;
}
static bool keyboard_command(u8 cmd) {
  for (unsigned attempt = 0; attempt < 3; ++attempt) {
    if (!ps2_write(0x60, cmd)) return false;
    bool resend = false;
    for (u32 n = 0; n < 200000; n++) {
      const u8 status = inb(0x64);
      if (!(status & 1)) continue;
      const u8 reply = inb(0x60);
      if (status & 0x20) continue; // AUX cannot acknowledge a keyboard command.
      if (status & 0xc0) return false;
      if (reply == 0xfa) return true;
      resend = reply == 0xfe;
      break;
    }
    if (!resend) return false;
  }
  return false;
}
[[gnu::noinline]] static void dispatch_device_irq(Frame* f) {
  u32 irq = f->vector - 32;
#if !PAVONIS_RAM_ONLY || PAVONIS_PROBE || PAVONIS_HP
  if (irq == 14 || irq == 15) { disk_irq(irq); }
#endif
  if (irq == 0) {
    pit::advance(ticks,tickHigh);
    process_tick(f);
  }
#ifdef PAVONIS_SHELL_BRIDGE
  if (irq == 4)
    shell_bridge_irq();
#endif
#if PAVONIS_REMOTE
  if (irq == 4) serial_log::interrupt();
#endif
  if (irq == 1) {
    u8 s = inb(0x64);
    if (s & 1) {
      u8 v = inb(0x60);
      if (!(s & 0x20)) {
        keyboard_irqs++;
        if (keyboard.push(v)) {
          // 目前唯一会唤醒线程的中断。终止进程和内存服务都在关中断段内交接线程，
          // 所以这里可以直接唤醒。
          terminal::keyboardQueued();
        }
      }
    }
  }
  if (irq >= 8)
    outb(0xa0, 0x20);
  outb(0x20, 0x20);
}

extern "C" void irq_dispatch(Frame* f) {
  if (f->vector < 32 || f->vector == 0x80)
    if (process_interrupt(f))
      return;
  if (f->vector < 32) {
    if (f->vector == 3) {
      pr_debug("BREAKPOINT exception handled\n");
      return;
    }
    if (fault_expected == f->vector && fault_resume) {
      fault_count++;
      f->eip = fault_resume;
      fault_expected = 0;
      fault_resume = 0;
      pr_debug("EXPECTED exception handled: ");
      pr_debug_hex(f->vector);
      pr_debug("\n");
      return;
    }
    panic_exception(f, (u32)(f+1), read_cr2());
  }
  if (f->vector == 0x80) {
    if (f->eax == 2) {
      f->eax = 32;
      return;
    }
    f->eax = 0xffffffffu;
    return;
  }
  if (f->vector >= 32 && f->vector < 48) {
    dispatch_device_irq(f);
    return;
  }
  panic("Unexpected interrupt", f->vector, f->eip);
}
void arch_double_fault_gate(u16 selector) {
  idt[8] = Gate{0, selector, 0, 0x85, 0};
}

void arch_init(void) {
  cli();
  outb(0x21, 0xff);
  outb(0xa1, 0xff);
  for (u32 i = 0; i < 256; i++) {
    u32 a = (u32)isr_table[i];
    idt[i] = (Gate){(u16)a, 8, 0, 0x8e, (u16)(a >> 16)};
  }
  idt[0x80].flags = 0xee;
  TablePointer p = {sizeof(idt) - 1, (u32)idt};
  __asm__ volatile("lidt %0" ::"m"(p));
  outb(0x20, 0x11);
  outb(0x80, 0);
  outb(0xa0, 0x11);
  outb(0x80, 0);
  outb(0x21, 0x20);
  outb(0x80, 0);
  outb(0xa1, 0x28);
  outb(0x80, 0);
  outb(0x21, 4);
  outb(0xa1, 2);
  outb(0x21, 1);
  outb(0xa1, 1);
  outb(0x21, 0xff);
  outb(0xa1, 0xff);
  outb(0x43, 0x36);
  outb(0x40, (u8)(1193182 / pit::Hz));
  outb(0x40, (u8)((1193182 / pit::Hz) >> 8));
  KLOG_PHASE("ps2.init");
  const bool disabled = ps2_write(0x64, 0xad) && ps2_write(0x64, 0xa7);
  for (u32 i = 0; i < 64 && (inb(0x64) & 1); i++)
    (void)inb(0x60);
  // Translate scan codes, enable IRQ1, keep AUX disabled.
  if (disabled && ps2_write(0x64, 0x60) && ps2_write(0x60, 0x61) &&
      ps2_write(0x64, 0xae) && !keyboard_command(0xf4))
    KLOG_WARNING("ps2","ack-unavailable","command",0xf4);
  outb(0x21, 0xf8);
  outb(0xa1, 0xff);
  pr_debug("IDT 256 gates, PIC remapped, PIT 100 Hz\n");
}
bool key_pending(void) { return keyboard.pending(); }
int key_read(void) { return keyboard.read(); }
int key_job_control(bool capture,bool consume) { return keyboard.jobKey(capture,consume); }

void kernel_tests(void) {
#ifdef PAVONIS_SHELL_BRIDGE
  char copy[] = "abcdef";
  if (memmove(copy + 1, copy, 5) != copy + 1 || !streq(copy, "aabcde") ||
      memmove(copy, copy + 1, 5) != copy || !streq(copy, "abcdee") ||
      memmove(copy, copy + 1, 0) != copy || memmove(copy, copy, 6) != copy ||
      !streq(copy, "abcdee")) {
    panic("memmove", 0, 0);
  }
#endif
  mmtest::page_allocator_test();
  mm::slab_selftest();
  mmtest::kmalloc_selftest();
  task::threadStorageSelfTest();
  mmtest::vma_selftest();
  mm::address_space_selftest();
  mm::range_selftest();
  kmap_selftest();
  __asm__ volatile("int3");
  u32 v = 2;
  __asm__ volatile("int $0x80" : "+a"(v)::"memory");
  if (v != 32)
    panic("INT80 ABI", v, 32);
#ifdef SELFTEST
  test_invalid_opcode();
  test_page_fault();
  if (fault_count != 2)
    panic("Exception recovery", fault_count, 2);
  pr_debug("FAULT recovery self-check passed\n");
#endif
  paging_protect_selftest();
}
static sync::Mutex handoffTest{};
static u32 handoffOrder, handoffWaiting;
static void mutex_waiter() {
  ++handoffWaiting;
  sync::Lock lock(handoffTest);
  if (!lock) { panic("Mutex waiter cancelled", 0, 0); }
  ++handoffOrder;
}
static void init_thread() {
  handoffTest.lock();
  if (task::startKernel(mutex_waiter) < 0 || task::startKernel(mutex_waiter) < 0) {
    panic("Mutex waiter allocation", 0, 0);
  }
  task::WaitQueue pause{};
  while (handoffWaiting != 2) { pause.wait(pause.epoch(), ticks + 1); }
  handoffTest.unlock();
  handoffTest.lock();
  if (handoffOrder != 2) { panic("Mutex barged ahead of waiters", handoffOrder, 0); }
  handoffTest.unlock();
  sync::Mutex test{};
  { sync::Lock lock(test); if (!lock || !test.owned()) panic("Mutex selftest", 0, 0); }
  { sync::Lock lock(test); if (!lock) panic("Mutex reuse selftest", 0, 0); }
  pr_debug("TASK kernel init and mutex self-check passed\n");
#if PAVONIS_HP
  pr_debug("PAVONIS storage=HpWorkspace\n");
  disk_hp_init();
#elif PAVONIS_PROBE
  pr_debug("PAVONIS storage=ProbeReadOnly\n");
  disk_probe();
#elif PAVONIS_RAM_ONLY
  pr_debug("PAVONIS storage=RamOnly\n");
#else
  pr_debug("PAVONIS storage=Auto\n");
  KLOG_PHASE("ata.init");
  disk_init();
#endif
  KLOG_PHASE("vfs.reclaim");
  if (vfs::start_reclaim_worker() != vfs::Status::Ok) { panic("VFS reclaim worker allocation", 0, 0); }
#ifdef PAVONIS_SHELL_BRIDGE
  vfs::reclaim_selftest();
#endif
  KLOG_PHASE("ext2.mount");
  fs::ext2::initialize_startup();
  KLOG_PHASE("runtime");
#ifdef PAVONIS_SHELL_BRIDGE
  terminal::consoleSelfTest();
  shell_bridge_init();
#else
  pr_debug("PAVONIS CLI ready\n");
  for (;;) {
    const u32 started = ticks;
    const int pid = process_launch_console();
    if (pid > 0) { task::waitForProcessCleanup((u32)pid); }
#if PAVONIS_HP
    if (pid>0) {
      const u32 deadline=ticks+12000;
      while ((!task::usersGone() || vfs::reclaim_work()) && (i32)(ticks-deadline)<0)
        pause.wait(pause.epoch(),ticks+1);
      const bool safe=task::usersGone() && !vfs::reclaim_work() && fs::ext2::finish_hp();
      const char* result=safe?"HP SAFE TO POWER OFF\n":"HP STOP FAILED - CHECK STORAGE\n";
      cli();
      con_clear(); con_write(result);
      serial_log::finish();
      con_flush();
      for (;;) halt();
    }
#endif
    if (pid<0) {
      KLOG_ERROR("console","launch-failed","status",pid);
      con_clear(); con_write("Console launch failed; retrying\n"); con_flush();
    }
    else KLOG_WARNING("console","host-restarting","pid",pid);
    if (pid < 0 || ticks - started < 100) {
      pause.wait(pause.epoch(), ticks + 100);
    }
  }
#endif
  pr_debug("PAVONIS CLI ready\n");
}
extern "C" void kmain(void) {
  serial_log::init();
  pr_debug("PAVONIS " PAVONIS_VERSION " native 32-bit kernel entered, CS=0x08\n");
#ifdef PAVONIS_BUILD_ID
  pr_debug("PAVONIS BUILD ID: " PAVONIS_BUILD_ID "\n");
#endif
  KLOG_PHASE("arch.init");
  arch_init();
  KLOG_PHASE("paging.bootstrap");
  paging_bootstrap();
  KLOG_PHASE("page.init");
  page_init();
  KLOG_PHASE("paging.kernel");
  init_kernel_page_tables();
  KLOG_PHASE("console.init");
  con_init();
  KLOG_PHASE("page.extended");
  page_publish_extended();
  KLOG_PHASE("cache.init");
  mm::cache::init();
  KLOG_PHASE("process.init");
  process_init();
  KLOG_PHASE("selftest");
  kernel_tests();
  KLOG_PHASE("rtc.init");
  rtc_init();
  serial_log::queueMode();
  KLOG_PHASE("irq.enable");
  sti();
  sync::selfTest();
  KLOG_PHASE("pit.wait");
  u32 begin = ticks;
  while (ticks - begin < 3)
    halt();
  pr_debug("TIMER IRQ0 delivered in protected mode\n");
#if PAVONIS_RAM_ONLY && PAVONIS_SERIAL_LOG
  pr_debug("TIMER masks=");
  pr_debug_hex(((u32)inb(0xa1) << 8) | inb(0x21));
  pr_debug(" divisor=");
  pr_debug_hex(1193182 / pit::Hz);
  pr_debug(" IF=");
  pr_debug_hex((sync::readState() & sync::InterruptEnabled) != 0);
  pr_debug("\n");
#endif
  KLOG_PHASE("task.start");
  if (task::startKernel(init_thread) < 0) panic("Kernel init allocation failed", 0, 0);
  // 每轮推进一次有界后台工作、至多派发一个线程，然后依据当前状态决定空闲。
  // PIT 保持周期运行，未来期限与轮询型设备仍可由后续 tick 推进。
  for (;;) {
    serial_log::poll();
    rtc_poll();
#ifdef PAVONIS_SHELL_BRIDGE
    shell_bridge_poll();
#endif
    task::step();
    cli();
    const u32 now = ticks;
    bool pending = task::hasWork(now) || rtc::hasWork(now);
#ifdef PAVONIS_SHELL_BRIDGE
    pending = pending || shellbridge::hasWork(now);
#endif
    if (pending) {
      task::continued();
      sti();
      continue;
    }
    task::beforeIdle();
    __asm__ volatile("" ::: "memory");
    idle_halt();
    __asm__ volatile("" ::: "memory");
  }
}
