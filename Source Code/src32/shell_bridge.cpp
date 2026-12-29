#if defined(SINO_SHELL_BRIDGE) || defined(SELFTEST)
#include "kernel.h"
#include "task/kernel_wait.h"
#include "klog.h"
#include "panic.h"
#include "work.h"
#include "run_bridge.h"
#include "task/task.h"
#include "disk.h"
#include "lib/kstring.h"
#include "mm/page.h"
#include "mm/page_cache.h"
#ifdef SINO_SHELL_BRIDGE
#include "mm/maintenance.h"
#include "mm/kmap.h"
extern "C" u32 disk_io_counts[3], system_read_counts[4];
namespace vfs { u32 measure_read(u32 offset, bool bypass, u32* report); u32 test_immutable(u32 id); u32 test_writable(u32 id, u32* report); }
#endif
#include "mm/test_fault.h"
#define LINE_SIZE 256
#define PIPE_SIZE 8192u
struct Sink { u8* data; u32 length, capacity; int overflow; };
struct Context { Sink* out; };
static void emit(Sink* sink, const void* bytes, u32 n) {
  const u8* p = (const u8*)bytes;
  if (sink && sink->data) {
    if (n > sink->capacity - sink->length) {
      sink->overflow = 1;
      return;
    }
    memcpy(sink->data + sink->length, p, n);
    sink->length += n;
    sink->data[sink->length] = 0;
  } else {
    klog_write_bytes(p, n);
  }
}
static void put(Sink* s, const char* text) {
  emit(s, text, strlen(text));
}
static void num(Sink* s, u32 n) {
  char b[11];
  number(n, b);
  put(s, b);
}
static void pool_stats(Sink* out, const char* label, mm::PagePoolStats stats) {
  static constexpr const char* state[] = {"Normal", "Low", "Critical"};
  put(out, label);
  num(out, stats.free);
  put(out, " free / ");
  num(out, stats.published);
  put(out, " published (watermark: ");
  put(out, state[(u32)stats.watermark]);
  put(out, ")\n");
}
static int error(Sink* s, const char* command, const char* reason) {
  put(s, command);
  put(s, ": ");
  put(s, reason);
  put(s, "\n");
  return 1;
}
static int parse_number(const char* s, u32* value) {
  if (!*s)
    return 0;
  u32 n = 0;
  while (*s) {
    if (*s < '0' || *s > '9' || n > 100000)
      return 0;
    n = n * 10 + (u32)(*s++ - '0');
  }
  *value = n;
  return 1;
}
static int run_program(Context* c, const char* path, const char* args) {
  int pid=process_launch_args(path,CAP_HOME,args);
  if(pid<0){return error(c->out,path,"native launch failed");}
  put(c->out,"Started user process ");num(c->out,(u32)pid);put(c->out,"\n");return 0;
}

static int command(Context* c,int argc,char** argv) {
  Sink* out=c->out; const char* cmd=argv[0];
  if (streq(cmd, "mem") || streq(cmd, "free")) {
    put(out, "Mapped usable range: ");
    num(out, phys_pfn_end * 4);
    put(out, " KiB\nFree memory: ");
    num(out, free_pages * 4);
    put(out, " KiB / ");
    num(out, free_pages);
    put(out, " pages (4 KiB each)\n");
    pool_stats(out, "Low pool: ", mm::page_pool_low());
    pool_stats(out, "High pool: ", mm::page_pool_high());
    return 0;
  }
  if (streq(cmd, "uptime")) {
    put(out, "up ");
    num(out, ticks / 100);
    put(out, " seconds (100 Hz kernel clock)\n");
    return 0;
  }
  if (streq(cmd, "ps")) {
    static ProcessSnapshot list[64];
    int count = process_list(list, 64);
    put(out, "PID  THREADS  PAGES  NATIVE APP\n");
    for (int i = 0; i < count; i++) {
      num(out, list[i].pid);
      put(out, "    ");
      num(out, list[i].threads);
      put(out, "        ");
      num(out, list[i].pages);
      put(out, "    ");
      put(out, list[i].name);
      put(out, "\n");
    }
    return 0;
  }
  if (streq(cmd, "kill")) {
    u32 pid;
    if (argc != 2 || !parse_number(argv[1], &pid))
      return error(out, cmd, "expected PID");
    return process_kill(pid) < 0 ? error(out, cmd, "no such process") : 0;
  }
  if (streq(cmd, "jobtest-stop")) {
    u32 pid, stop;
    if (argc != 3 || !parse_number(argv[1], &pid) || !parse_number(argv[2], &stop) || stop > 1 ||
        !task::testStopGroup(pid, stop)) return error(out, cmd, "expected pause probe PID and state change");
    return 0;
  }
#ifdef SINO_SHELL_BRIDGE
  if (streq(cmd, "mmtest-cache-pressure")) {
    const auto s = mm::cache::stats();
    const auto& r = mm::cache::reclaimed;
    const u32 values[] = {free_pages, mm::page_pool_low().free, mm::page_pool_high().free,
      s.low.limit, s.low.resident, s.low.reclaimable(), s.low.held(),
      s.high.limit, s.high.resident, s.high.reclaimable(), s.high.held(), s.metadataPages,
      r.turns, r.deferred, r.releasedLow, r.releasedHigh, r.metadata, r.admissions,
      memory_maintenance_stats.maxUnits, kmap_active_slots(), s.high.probation, s.high.protectedPages};
    for (u32 n : values) { num(out, n); put(out, " "); }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-fill") || streq(cmd, "mmtest-cache-window")) {
    u32 count;
    if (argc != 2 || !parse_number(argv[1], &count)) { return 1; }
    bool ok = streq(cmd, "mmtest-cache-fill") ? mm::cache::testFill(count) : mm::cache::testWindow(count);
    return ok ? 0 : 1;
  }

  if (streq(cmd, "mmtest-cache-trim")) {
    using namespace mm::cache;
    const auto before = stats();
    const u32 total = free_pages + before.high.resident + before.low.resident + before.metadataPages;
    for (u32 i = 0; i < 32; ++i) {
      if (!evict(true) && !evict(false)) { break; }
    }
    const auto after = stats();
    const u32 remaining = after.high.resident + after.low.resident;
    if (free_pages + remaining + after.metadataPages != total ||
        (!remaining && (after.files || after.stale || after.metadataPages))) {
      return error(out, cmd, "cache accounting mismatch");
    }
    num(out, remaining); put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-stats")) {
    const auto s = mm::cache::stats();
    u32 commands = 0;
    for (const auto& drive : disk_reads) commands += drive.commands;
    const u32 values[] = {ticks, commands, system_read_counts[0], system_read_counts[1],
                          system_read_counts[2], s.hits, s.misses, mm::cache::bypasses, s.high.resident,
                          s.low.resident, s.metadataPages, system_read_counts[3]};
    for (u32 n : values) { num(out, n); put(out, " "); }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-deny")) {
    u32 mode;
    if (argc != 2 || !parse_number(argv[1], &mode) || mode > 2) { return 1; }
    mm::cache::failure = static_cast<mm::cache::Failure>(mode);
    return 0;
  }
  if (streq(cmd, "ata-groups")) {
    for (const auto& disk : disks) { num(out, disk.readGroup); put(out, " "); }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "ata-content")) {
    num(out, disk_reads[1].content); put(out, "\n");
    return 0;
  }
  if (streq(cmd, "ata-sample")) {
    u32 offset, bytes, mode, sample[7]{};
    if (argc != 4 || !parse_number(argv[1], &offset) || !parse_number(argv[2], &bytes) ||
        !parse_number(argv[3], &mode) || !disk_sample(offset, bytes, mode, sample)) return 1;
    for (u32 word : sample) { num(out, word); put(out, " "); }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-scan")) {
    u32 offset, bypass, sample[20]{};
    if (argc != 3 || !parse_number(argv[1], &offset) || !parse_number(argv[2], &bypass) || bypass > 1) { return 1; }
    num(out, vfs::measure_read(offset, bypass, sample));
    for (u32 word : sample) { put(out, " "); num(out, word); }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-write")) {
    u32 id, report[24]{};
    if (argc != 2 || !parse_number(argv[1], &id) || id < 1 || id > 7) { return 1; }
    num(out, vfs::test_writable(id, report));
    if (id == 1) { for (u32 word : report) { put(out, " "); num(out, word); } }
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache-read")) {
    u32 id;
    if (argc != 2 || !parse_number(argv[1], &id) || id < 2 || id > 4) { return 1; }
    num(out, vfs::test_immutable(id)); put(out, "\n");
    return 0;
  }
  if (streq(cmd, "mmtest-cache")) {
    u32 id;
    if (argc != 2 || !parse_number(argv[1], &id) || id < 1 || id > 6) { return 1; }
    put(out, "cache check "); num(out, id); put(out, " line ");
    num(out, mm::cache::test(id)); put(out, "\n");
    return 0;
  }
#endif
  if (streq(cmd, "mmtest-hold")) {
    u32 kind, phase;
    if(argc!=3 || !parse_number(argv[1],&kind) || !parse_number(argv[2],&phase) || !task::testTransactionHold(kind,phase)) { return error(out,cmd,"expected kind 0..2 and phase 0..3"); }
    return 0;
  }
  if (streq(cmd, "mmtest-cleanup-wait")) {
    u32 pid;
    if (argc != 2 || !parse_number(argv[1], &pid) || !task::testCleanupHold(pid)) {
      return error(out, cmd, "expected live reclaim probe PID, or 0 to release");
    }
    return 0;
  }
  if (streq(cmd, "mmtest-reclaim-harness")) {
    u32 pid;
    if (argc != 2 || !parse_number(argv[1], &pid) || !task::testProtectReclaimHarness(pid)) { return error(out, cmd, "expected live sessionless brokerqa harness PID"); }
    return 0;
  }
  if (streq(cmd, "mmtest-watermark")) {
    if (argc == 2 && streq(argv[1], "reset")) {
      mmtest::restoreWatermarks();
      mmtest::restorePoolWatermarks();
    } else if (argc == 5) {
      u32 critLow, normLow, critHigh, normHigh;
      if (!parse_number(argv[1], &critLow) || !parse_number(argv[2], &normLow) ||
          !parse_number(argv[3], &critHigh) || !parse_number(argv[4], &normHigh) ||
          !mmtest::overridePoolWatermarks(critLow, normLow, critHigh, normHigh)) {
        return error(out, cmd, "invalid pool thresholds");
      }
      num(out, (u32)mm::page_watermark_low());
      put(out, " ");
      num(out, (u32)mm::page_watermark_high());
      put(out, "\n");
      return 0;
    } else {
      u32 criticalBelow, normalAbove;
      if (argc != 3 || !parse_number(argv[1], &criticalBelow) ||
          !parse_number(argv[2], &normalAbove) || !mmtest::overrideWatermarks(criticalBelow, normalAbove)) {
        return error(out, cmd, "expected integer watermarks or reset");
      }
    }
    num(out, (u32)mm::page_watermark());
    put(out, "\n");
    return 0;
  }
  if (streq(cmd, "nettest")) {
    return process_launch("/boot/nettest.xqtb", CAP_HOME | CAP_NETWORK) < 0
               ? error(out, cmd, "network test cannot start")
               : 0;
  }
  if (streq(cmd, "run")) {
    if (argc >= 2 && streq(argv[1], "-s")) {
      if (argc < 3 || argc > 4) return error(out, cmd, "run -s native.xqtb [argument]");
      int pid = process_launch_strict(argv[2], argc == 4 ? argv[3] : "");
      if (pid < 0) return error(out, cmd, "native launch failed");
      put(out, "Started user process "); num(out, (u32)pid); put(out, "\n");
      return 0;
    }
    if (argc < 2 || argc > 3)
      return error(out, cmd, "run native.xqtb [argument]");
    return run_program(c, argv[1], argc == 3 ? argv[2] : "");
  }
  if (streq(cmd, "probe-continue")) {
    return argc==1 && task::testContinueReady()?0:error(out,cmd,"no waiting probe");
  }
  if (streq(cmd, "disktest")) {
    u32 mode, duration;
    if (argc != 3 || !parse_number(argv[1], &mode) || !parse_number(argv[2], &duration)) return 2;
    return disk_test(mode, duration) < 0 ? 1 : 0;
  }
  return error(out,cmd,"unsupported host control operation");
}

// Private host control channel: no file interpreter, expansion, redirection or scripts.
static int execute(char* text, Sink* out, int) {
  char* argv[8]; int argc=0; char* read=text; char* write=text;
  while (*read) {
    while (*read==' ' || *read=='\t') ++read;
    if (!*read) break;
    if (argc==8) return S_LIMIT;
    argv[argc++]=write; char quote=0;
    while (*read && (quote || (*read!=' ' && *read!='\t'))) {
      char ch=*read++;
      if(ch=='"' || ch==39) { if(!quote){quote=ch;continue;} if(quote==ch){quote=0;continue;} }
      *write++=ch;
    }
    if(quote) return S_INVALID;
    if(*read) ++read;
    *write++=0;
  }
  if(!argc) return S_INVALID;
  Context c{out}; return command(&c,argc,argv);
}
#ifdef SINO_SHELL_BRIDGE
#define BRIDGE_UART 0x3f8
static u8* bridge_request; /* Two pages, only in explicit command-channel builds. */
static u8* bridge_rx;
static volatile u32 bridge_rx_head, bridge_rx_tail, bridge_rx_overflow;
static u8 bridge_output[PIPE_SIZE + 1];
static u32 bridge_reply[5];
static u32 bridge_received, bridge_needed, bridge_sent, bridge_size,
    bridge_updated;
static task::WaitQueue command_ready;
static bool command_busy, command_done, command_aborted;
static u32 command_id, command_length, command_flags;
static int command_status;
static char command_text[LINE_SIZE];
static u8 command_output[PIPE_SIZE + 1];
static void command_thread() {
  for (;;) {
    const u32 epoch = command_ready.epoch();
    if (!command_busy || command_done) { command_ready.wait(epoch); continue; }
    Sink captured = {command_output, 0, PIPE_SIZE, 0};
    command_status = execute(command_text, &captured, 0);
    command_length = captured.length; command_flags = captured.overflow ? 1u : 0u;
    command_done = true;
  }
}

bool shellbridge::hasWork(u32 now) {
  if (!bridge_request) {
    return false;
  }
  if (bridge_rx_overflow || runbridge::hasWork(now)) {
    return true;
  }
  // 回复未完成时只推进 TX；不能因积压 RX 而等待尚未就绪的 TX 忙转。
  if (bridge_size) {
    const u8 status = inb(BRIDGE_UART + 5);
    if (status & 0x1e) {
      // LSR 读取会清除错误位，不能让空闲检查吞掉原 IRQ 路径应报告的错误。
      bridge_rx_overflow = 1;
      return true;
    }
    return (status & 0x20) != 0;
  }
  if (command_done) return true;
  // 未进入软件环的 RX 由 UART IRQ（或保留的周期轮询）推进。
  return bridge_rx_tail != bridge_rx_head ||
         (bridge_received && now - bridge_updated > 200);
}

void shell_bridge_init(void) {
  bridge_request = (u8*)kpage_alloc_contiguous(2);
  bridge_rx = (u8*)kpage_alloc_contiguous(2);
  if (!bridge_request || !bridge_rx) {
    if (bridge_request) kpage_free_contiguous(bridge_request, 2);
    if (bridge_rx) kpage_free_contiguous(bridge_rx, 2);
    bridge_request = bridge_rx = 0;
    KLOG_ERROR("SINO","SHELL BRIDGE allocation failed","pages",2); return;
  }
  bridge_rx_head = bridge_rx_tail = bridge_rx_overflow = 0;
  run_bridge_init();
  if (task::startKernel(command_thread) < 0) { panic("Shell worker allocation failed", 0, 0); }
  outb(BRIDGE_UART + 1, 0);
  outb(BRIDGE_UART + 3, 0x80);
  outb(BRIDGE_UART, 1); /* 115200 baud, 8N1. */
  outb(BRIDGE_UART + 1, 0);
  outb(BRIDGE_UART + 3, 3);
  outb(BRIDGE_UART + 2, 7);
  outb(BRIDGE_UART + 4, 11); /* DTR/RTS/OUT2 routes the UART IRQ. */
  bridge_received = bridge_sent = bridge_size = 0;
  bridge_needed = 12;
  outb(0x21, inb(0x21) & (u8)~16u);
  outb(BRIDGE_UART + 1, 1); /* Receive only; no parsing or allocation in IRQ. */
  pr_debug("SINO SHELL BRIDGE v1 ready\n");
}

void shell_bridge_irq(void) {
  if (!bridge_rx) return;
  for (u32 budget = 0; budget < 16; budget++) {
    u8 status = inb(BRIDGE_UART + 5);
    if (status & 0x1e) bridge_rx_overflow = 1;
    if (!(status & 1)) break;
    u8 byte = inb(BRIDGE_UART);
    u32 next = (bridge_rx_head + 1) & 8191u;
    if (next == bridge_rx_tail) { bridge_rx_overflow = 1; continue; }
    bridge_rx[bridge_rx_head] = byte;
    __asm__ volatile("" ::: "memory");
    bridge_rx_head = next;
  }
}

static void bridge_complete(int status, u32 flags, u32 size) {
  bridge_reply[0] = *(u32*)bridge_request == 0x32534353u ? 0x32524353u : 0x31524353u;
  bridge_reply[1] = *(u32*)(bridge_request + 4);
  bridge_reply[2] = (u32)status;
  bridge_reply[3] = flags;
  bridge_reply[4] = size;
  bridge_size = sizeof(bridge_reply) + size;
  bridge_sent = 0;
  bridge_received = 0;
  bridge_needed = 12;
}

void shell_bridge_poll(void) {
  if (!bridge_request) return;
  /* Also drain a bounded burst in case an edge was coalesced while the FIFO
     remained nonempty. Mask IRQs so the ring still has a single producer. */
  u32 receive_flags;
  __asm__ volatile("pushfl; popl %0; cli":"=r"(receive_flags)::"memory");
  shell_bridge_irq();
  if (receive_flags & 0x200) sti();
  if (bridge_rx_overflow) {
    u32 flags; __asm__ volatile("pushfl; popl %0; cli":"=r"(flags)::"memory");
    bridge_rx_tail = bridge_rx_head; bridge_rx_overflow = 0;
    if (flags & 0x200) sti();
    bridge_received = bridge_size = bridge_sent = 0; bridge_needed = 12;
    if (command_busy) command_aborted = true;
    run_bridge_abort(); KLOG_ERROR("SHELL","BRIDGE RX overflow; session aborted","capacity",8192);
    return;
  }
  run_bridge_tick();
  /* Never wait for the peer to receive output. */
  if (bridge_size) {
    for (u32 budget = 0; budget < 128 && bridge_sent < bridge_size;) {
      if (!(inb(BRIDGE_UART + 5) & 0x20))
        return;
      /* FCR enables the 16550's 16-byte TX FIFO. THRE means it is empty;
         fill one bounded burst instead of waiting one timer tick per byte. */
      for (u32 burst = 0; burst < 16 && bridge_sent < bridge_size && budget < 128; burst++, budget++) {
        u32 offset = bridge_sent++;
        u8 byte = offset < sizeof(bridge_reply)
                      ? ((u8*)bridge_reply)[offset]
                      : bridge_output[offset - sizeof(bridge_reply)];
        outb(BRIDGE_UART, byte);
      }
    }
    if (bridge_sent == bridge_size)
      bridge_size = 0;
    return;
  }
  if (command_done) {
    if (!command_aborted) {
      bridge_reply[0] = 0x31524353u; bridge_reply[1] = command_id;
      bridge_reply[2] = (u32)command_status; bridge_reply[3] = command_flags;
      bridge_reply[4] = command_length;
      memcpy(bridge_output, command_output, command_length);
      bridge_size = sizeof(bridge_reply) + command_length; bridge_sent = 0;
    }
    command_busy = command_done = command_aborted = false;
    return;
  }
  /* Discard an incomplete frame after two seconds. Host timeout remains
     responsible for commands that do not return (e.g. halt or sleep). */
  if (bridge_received && ticks - bridge_updated > 200) {
    bridge_received = 0;
    bridge_needed = 12;
  }
  for (u32 budget = 0; budget < 128 && bridge_rx_tail != bridge_rx_head; budget++) {
    __asm__ volatile("" ::: "memory");
    u8 byte = bridge_rx[bridge_rx_tail];
    __asm__ volatile("" ::: "memory");
    bridge_rx_tail = (bridge_rx_tail + 1) & 8191u;
    bridge_request[bridge_received++] = byte;
    bridge_updated = ticks;
    if (bridge_received == 4 && *(u32*)bridge_request != 0x31534353u &&
        *(u32*)bridge_request != 0x32534353u) {
      /* Find a frame boundary after a corrupt prefix. */
      memcpy(bridge_request, bridge_request + 1, 3);
      bridge_received = 3;
    }
    if (bridge_received == 12) {
      u32 size = *(u32*)(bridge_request + 8);
      if ((*(u32*)bridge_request == 0x31534353u && size >= LINE_SIZE) ||
          size > RUN_BRIDGE_PAYLOAD) {
        bridge_complete(S_INVALID, 0, 0);
        return;
      }
      bridge_needed = 12 + size;
    }
    if (bridge_received == bridge_needed) {
      u32 size = bridge_needed - 12;
      if (*(u32*)bridge_request == 0x32534353u) {
        int status;
        u32 output = run_bridge_request(bridge_request + 12, size,
            *(u32*)(bridge_request + 4), bridge_output, &status);
        bridge_complete(status, 0, output);
        return;
      }
      for (u32 i = 0; i < size; i++) {
        u8 byte = bridge_request[12 + i];
        if (!byte || byte == '\n' || byte == '\r') {
          bridge_complete(S_INVALID, 0, 0);
          return;
        }
      }
      if (command_busy) { bridge_complete(S_AGAIN, 0, 0); return; }
      memcpy(command_text, bridge_request + 12, size); command_text[size] = 0;
      command_id = *(u32*)(bridge_request + 4);
      command_busy = true; command_done = command_aborted = false;
      bridge_received = 0; bridge_needed = 12;
      command_ready.notifyAll();
      return;
    }
  }
}
#else
void shell_bridge_init(void) {
}
void shell_bridge_poll(void) {
}
void shell_bridge_irq(void) {
}
#endif

#endif
