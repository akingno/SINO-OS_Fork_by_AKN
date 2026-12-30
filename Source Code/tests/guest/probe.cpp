#include "file_fixture.h"
#include "sdk.h"
#include "handle_fixture.h"
#include "scheduler_probe.h"
#include "event_probe.h"
#include "thread_probe.h"
#include "pid_probe.h"
#include "sleep_probe.h"
#include "disk_probe.h"
#include "task_liveness_probe.h"
#include "stack_memory_probe.h"
#include "process_management_probe.h"
#include "job_probe.h"
#include "pause_probe.h"
#include "floating_probe.h"
#include "crash_probe.h"
static int TestInvalidRead(void* output,u32 bytes){
 int d=GrantDirectory("/boot",FS_READ|FS_LOOKUP);if(d<0)return d;int f=OpenAtV2(d,"readme.txt",FS_READ);Close(d);if(f<0)return f;int r=FileReadAtV2(f,0,output,bytes);Close(f);return r;
}
static volatile int worker_done;
static int event_handle;
static u32 time_buffer[4];
static u32 check_count;
static int worker(void*) {
  worker_done = 123;
  api(SYS_EVENT_SET, (u32)event_handle, 1, 0);
  return S_OK;
}
static void check(int ok, const char *s) {
  check_count++;
  if (!ok) {
    Log("USER PROBE FAIL: ");
    Log(s);
    Log("\n");
    Exit(1);
  }
}
/* Text-only core contracts. */
static u8 contracts_data[MAX_FILE+1];
static int mark_bad_abi(void) {
  const char* path = "/home/user/abi-check.xqtb";
  const int size = TestRead(path, contracts_data, MAX_FILE);
  int i=0;
  while (i+12<=size) {
    u32 j=0;
    while (j<8 && contracts_data[i+j]=="Pavonis"[j]) ++j;
    if (j==8) break;
    ++i;
  }
  check(i+12<=size && contracts_data[i+8]==1, "Pavonis fixture note");
  contracts_data[i+8]=2;
  check(TestWrite(path, contracts_data, (u32)size) == S_OK, "XQTB fixture version changed");
  Log("BAD ABI FIXTURE READY\n");
  return 0;
}
static void contracts_files(int verify_only) {
  const char *saved = "/home/user/contracts-persist.bin";
  if (!verify_only) {
    check(TestMkdir("/home/user/contracts-api") == 0, "contracts mkdir");
    for (u32 i = 0; i < MAX_FILE; i++)
      contracts_data[i] = (u8)(i * 37u + 11u);
    check(TestWrite("/home/user/contracts-api/a.bin", contracts_data, MAX_FILE) == 0,
          "64 KiB binary write");
    contracts_data[0] = 0xcc;
    check(TestRead("/home/user/contracts-api/a.bin", contracts_data, MAX_FILE - 1) ==
                  S_LIMIT && contracts_data[0] == 0xcc,
          "whole-file short buffer untouched");
    check(TestRead("/home/user/contracts-api/a.bin", contracts_data, MAX_FILE) == MAX_FILE,
          "64 KiB binary read");
    int equal = 1;
    for (u32 i = 0; i < MAX_FILE; i++)
      if (contracts_data[i] != (u8)(i * 37u + 11u))
        equal = 0;
    check(equal, "binary bytes including NUL preserved");
    check(TestWrite("/home/user/contracts-api/a.bin",contracts_data,MAX_FILE+1)==0,"file length exceeds one IO chunk");
    check(TestWrite("/home/user/contracts-api/a.bin", "short", 5) == 0 &&
              TestRead("/home/user/contracts-api/a.bin", contracts_data, MAX_FILE) == 5,
          "overwrite shrinks file");
    check(TestMove("/home/user/contracts-api/a.bin","/home/user/contracts-api/b.bin") == 0,
          "move file");
    TestFileInfo info[2];
    check(TestList("/home/user/contracts-api", info, 2) == 1 &&
              streq(info[0].name, "b.bin") && info[0].size == 5 && !info[0].dir,
          "list moved file");
    check(TestRemove("/home/user/contracts-api/b.bin", 0) == 0 &&
              TestRemove("/home/user/contracts-api", 1) == 0,
          "file and directory cleanup");
    for (u32 i = 0; i < 257; i++)
      contracts_data[i] = (u8)(i * 37u + 11u);
    check(TestWrite(saved, contracts_data, 257) == 0 && TestSync() == 0,
          "persistent binary commit");
  }
  check(TestRead(saved, contracts_data, MAX_FILE) == 257, "persistent binary length");
  int equal = 1;
  for (u32 i = 0; i < 257; i++)
    if (contracts_data[i] != (u8)(i * 37u + 11u))
      equal = 0;
  check(equal, "persistent binary content");
}
static void contracts_headless(void) {
  check(*(const u8*)(USER_ARGUMENTS+256)==0,"retired executable text reserved zero");
  check(api(0xffffffffu, 0, 0, 0) == S_INVALID, "unknown syscall rejected");
  check(TestInvalidRead((void*)USER_ARGUMENTS,4) == S_INVALID,
        "readonly launch page output denied");
  check(TestWrite("/home/user/contracts-invalid", (const void *)0x100000, 4) ==
              S_INVALID, "kernel source pointer denied");
  check(TestRead("/home/user/contracts-invalid", contracts_data, MAX_FILE) == S_NOTFOUND,
        "invalid write has no file side effect");
  Log("CONTRACT CHECK permissions-pointers PASS\n");
  int original = api(SYS_EVENT_CREATE, 0, 0, 0);
  check(original > 0, "event allocation");
  int read_only = api(SYS_DUP, (u32)original, 1, 0);
  check(read_only > 0 && api(SYS_EVENT_SET, (u32)read_only, 1, 0) == S_BADHANDLE,
        "duplicate rights reduced");
  check(api(SYS_EVENT_WAIT, (u32)read_only, 0, 0) == S_AGAIN &&
              api(SYS_EVENT_SET, (u32)original, 1, 0) == 0 &&
              Close(original) == 0 &&
              api(SYS_EVENT_WAIT, (u32)read_only, 0, 0) == 0,
        "duplicate retains event after original close");
  check(Close(read_only) == 0 && Close(read_only) == S_BADHANDLE,
        "duplicate stale close denied");
  const u32 available = handle_fixture::capacity() - 1;
  int handles[handle_fixture::SlotMask];
  for (u32 i = 0; i < available; i++) {
    handles[i] = api(SYS_EVENT_CREATE, 0, 0, 0);
    check(handles[i] > 0, "fill local handle table");
  }
  check(api(SYS_EVENT_CREATE, 0, 0, 0) == S_LIMIT, "local handle limit");
  for (u32 i = 0; i < available; i++)
    check(Close(handles[i]) == 0, "handle limit cleanup");
  Log("CONTRACT CHECK handles-rights-limit PASS\n");
  contracts_files(0);
  check(TestRemove("/home/user/probe.txt", 0) == 0, "shared probe file cleanup");
  Log("CONTRACT CHECK files-binary-limit-sync PASS\n");
  char count[12];
  number(check_count, count);
  Log("CONTRACT PROBE PASS checks=");
  Log(count);
  Log("\n");
}
int main(int argc, char** argv) {
  const char *arg = Arguments();
  if (StartupVector() && argc == 2) arg = argv[1];
  static CliInfo sleepCli; char* sleepArgv[17];
  if (!*arg && CliArguments(&sleepCli, sleepArgv, 17) > 0) { arg = sleepArgv[0]; }
  if (streq(arg, "/fault")) { *(volatile u32*)0x100000 = 1; return 1; }
  if (streq(arg, "/iofault")) { __asm__ volatile("outb %%al,%%dx" ::"a"(255), "d"(0x21)); return 1; }
  if (streq(arg, "/udfault")) { __asm__ volatile("ud2"); return 1; }
  if (streq(arg, "/sse")) { __asm__ volatile("xorps %xmm0, %xmm0"); return 1; }
  if (streq(arg, "/x87")) { __asm__ volatile("fnop"); return 0; }
  if (streq(arg, "/mmx")) { __asm__ volatile("pxor %mm0, %mm0"); return 0; }
  if (pauseprobe::matches(arg)) return pauseprobe::run(arg);
  if (arg[0]=='/' && arg[1]=='j' && arg[2]=='1' && arg[3]=='7' && arg[4]=='-') { return jobprobe::run(arg); }
  if (arg[0] == '/' && arg[1] == 'p' && arg[2] == '1' && arg[3] == '6' && arg[4] == '-') { return processprobe::run(arg); }
  if (arg[0]=='/' && arg[1]=='s' && arg[2]=='t' && arg[3]=='a' && arg[4]=='c' && arg[5]=='k' && arg[6]=='-') { return stackmemory::run(arg); }
  if (streq(arg,"/audit-gate") || streq(arg,"/audit-fair") || streq(arg,"/audit-bulk")) { return liveness::run(arg); }
  if (streq(arg, "/disk-read") || streq(arg, "/disk-speed") || streq(arg, "/disk-a") || streq(arg, "/disk-b") || streq(arg, "/disk-output") || streq(arg, "/disk-verify")) return diskprobe::run(arg);
  if (pidprobe::matches(arg)) { return pidprobe::run(arg); }
  if (threadprobe::matches(arg)) { return threadprobe::run(arg); }
  if (eventprobe::matches(arg)) {
    return eventprobe::run(arg);
  }
  if (arg[0] == '/' && arg[1] == 's' && arg[2] == 'l' && arg[3] == 'e' && arg[4] == 'e' && arg[5] == 'p' && arg[6] == '-') { return sleepprobe::run(arg); }
  if (arg[0]=='/' && arg[1]=='c' && arg[2]=='r' && arg[3]=='-') return crashprobe::run(arg+4);
  if (arg[0]=='/' && arg[1]=='f'  && arg[2]=='p' && arg[3]=='-') return floating::run(arg+4);
  if (streq(arg,"/log-wrap")) {
    static char ring[KERNEL_LOG_BYTES], block[1024];
    for (int i=0;i<21;++i) {
      memset(block,'A'+i,sizeof(block));
      if (api(SYS_LOG,(u32)block,0,sizeof(block))!=1024) return 1;
    }
    if (ReadKernelLog(ring,sizeof(ring))!=(int)sizeof(ring)) return 2;
    for (u32 i=0;i<sizeof(ring);++i) if (ring[i]!='F'+(int)(i/1024)) return 3;
    if (ReadKernelLog(block,3)!=3 || block[0]!='U' || block[2]!='U') return 4;
    Log("\nLOG WRAP PASS\n"); return 0;
  }
  if (streq(arg, "/schedule-irq")) { return schedulerprobe::irq(); }
  if (streq(arg, "/schedule-latency")) { schedulerprobe::measure(); Log("SCHED LATENCY PASS\n"); return 0; }
  if (streq(arg, "/schedule")) {
    return schedulerprobe::run();
  }
  if (streq(arg, "/mark-bad-abi")) {
    return mark_bad_abi();
  }
  if (streq(arg, "/contracts-fail"))
    check(0, "intentional core runner failure");
  if (streq(arg, "/contracts-read")) {
    contracts_files(1);
    Log("CONTRACT PERSISTENCE PASS\n");
    return 0;
  }
  check(api(0x117,1,0,0)==S_INVALID && api(0x122,0,0,0)==S_INVALID,
        "reserved ABI range boundaries");
  for (int i = 0; i < 4; i++)
    time_buffer[i] = 0xccccccccu;
  check(api(SYS_TIME, (u32)time_buffer, 11, 0) == S_INVALID &&
            time_buffer[0] == 0xccccccccu,
        "time short buffer untouched");
  check(api(SYS_TIME, 0, 12, 0) == S_INVALID &&
            api(SYS_TIME, 0xffffffffu, 12, 0) == S_INVALID,
        "time invalid pointers");
  check(api(SYS_TIME, 0x100000, 12, 0) == S_INVALID, "time kernel output");
  check(api(SYS_TIME, USER_BASE, 12, 0) == S_INVALID,
        "time readonly code output");
  check(api(SYS_TIME, USER_MAIN_STACK_TOP - 8, 12, 0) == S_INVALID,
        "time stack guard crossing");
  check(api(SYS_TIME, (u32)time_buffer, sizeof(time_buffer), 0) == 0 &&
            time_buffer[0] < 24 && time_buffer[1] < 60 && time_buffer[2] < 60 &&
            time_buffer[3] == 0xccccccccu,
        "time bounded output");
  Log("TIME ABI PASS: pointer rights capacity and output bounds\n");
  check(TestInvalidRead((void*)0x100000,20) == S_INVALID,
        "kernel pointer");
  check(TestWrite("/etc/hacked", "bad", 3) == S_DENIED, "protected directory");
  check(TestWrite("/home/user/../../etc/hacked", "bad", 3) == S_DENIED,
        "canonical traversal");
  event_handle = api(SYS_EVENT_CREATE, 0, 0, 0);
  check(event_handle > 0, "event create");
  check(pavonis::thread::create(worker, nullptr, ThreadCreateFlags::Detached) > 0,
        "thread creation");
  while (!worker_done)
    Yield(1);
  check(worker_done == 123 && api(SYS_EVENT_WAIT, (u32)event_handle, 0, 0) == 0,
        "thread shared address space/event");
  check(Close(event_handle) == 0 && Close(event_handle) == S_BADHANDLE,
        "closed handle");
  int next = api(SYS_EVENT_CREATE, 0, 0, 0);
  check(next > 0 && next != event_handle &&
            api(SYS_EVENT_SET, (u32)event_handle, 1, 0) == S_BADHANDLE,
        "stale generation");
  Close(next);
  check(TestWrite("/home/user/probe.txt", "ring3 file\n", 11) == 0,
        "write user file");
  Log("RING3 PROBE PASS: threads events pointers permissions handles VFS\n");
  if (streq(arg, "/contracts")) {
    contracts_headless();
    return 0;
  }
  return 0;
}
