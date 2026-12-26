#ifndef SINO_PROCESS_MANAGEMENT_PROBE_H
#define SINO_PROCESS_MANAGEMENT_PROBE_H
#include "process_create.h"
namespace processprobe {
static CliInfo cli;
static u8 buffer[4096];
static void require(bool ok, const char* message) {
  if (!ok) { Log("USER PROBE FAIL: process management "); Log(message); Log("\n"); Exit(1); }
}
static u32 pidOf(int handle) {
  for (const auto& child : test_children) { if (child.handle == handle) { return child.pid; } }
  require(false, "missing child identity"); return 0;
}
static ProcessCompletion done(int handle) {
  ProcessCompletion result{};
  require(WaitProcess(handle, &result, 2000) == S_OK, "wait for final cleanup");
  require(result.reason != PROCESS_FAULTED, "unexpected child fault");
  require(Close(handle) == S_OK, "close observer"); return result;
}
static int child(const char* mode) {
  int handle = TestSpawn("/boot/probe.snx", mode); require(handle > 0, "create child"); return handle;
}
static ProcessInfoV2 details(u32 pid) {
  ProcessInfoV2 info{sizeof(ProcessInfoV2), 2}; require(ProcessDetails(pid, &info) == S_OK, "parent or manager details"); return info;
}
static void absent(u32 pid) {
  const u32 begin = StreamTicks();
  ProcessInfoV2 info{sizeof(ProcessInfoV2), 2};
  while (ProcessDetails(pid, &info) != S_NOTFOUND) { require(StreamTicks() - begin < 1000, "cleanup ends identity"); Yield(1); }
}
static int session(int control, const char* mode) {
  ProcessCreateSpec spec{}; u32 pid = 0, offset = 0;
  spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
  spec.image_directory = StartBootDirectory(); spec.path = (u32)"probe.snx";
  spec.control = control;
  spec.boot_directory = spec.image_directory; spec.boot_rights = FS_READ | FS_LOOKUP | FS_ENUM | FS_EXECUTE | FS_DELEGATE;
  { spec.argc = 1; spec.argv_bytes = strlen(mode) + 1; spec.argv = (u32)mode; spec.offsets = (u32)&offset; }
  int handle = CreateProcess(&spec, &pid); require(handle > 0, "session create"); return TestRemember(handle, pid);
}
static u32 readPid(int control) {
  u32 result = 0, begin = StreamTicks(); int bytes;
  while ((bytes = TerminalDrain(control, &result, sizeof(result))) == S_AGAIN) { require(StreamTicks() - begin < 300, "descendant notification"); Yield(1); }
  require(bytes == sizeof(result) && result, "complete descendant identity"); return result;
}
static u64 clock() { u32 low, high; __asm__ volatile("rdtsc" : "=a"(low), "=d"(high)); return ((u64)high << 32) | low; }
static int compute(void*) {
  const u32 begin = StreamTicks(); volatile u32 value = 1;
  while (StreamTicks() - begin < 20) { for (u32 i = 0; i < 50000; ++i) { value = value * 1664525u + 1013904223u; } }
  return (int)(value & 0);
}
static int run(const char* mode) {
  if (streq(mode,"/p16-sched-busy") || streq(mode,"/p16-sched-yield") || streq(mode,"/p16-sched-sleep")) {
    const u32 begin=StreamTicks(); const u64 first=clock(); Yield(4);
    const u64 half=(clock()-first)>>3;
    while(StreamTicks()-begin<250) {
      if(streq(mode,"/p16-sched-yield")) { Yield(0); }
      else if(streq(mode,"/p16-sched-sleep")) { const u64 start=clock(); while(clock()-start<half) {} Yield(1); }
    }
    return 0;
  }
  if (streq(mode,"/p16-sched-root")) {
    int children[3]={child("/p16-sched-busy"),child("/p16-sched-yield"),child("/p16-sched-sleep")};
    bool lowered[3]={}; const u32 begin=StreamTicks();
    while(StreamTicks()-begin<150) {
      Yield(3); static ProcessInfoV2 rows[8];
      ProcessList list{sizeof(list),2,(u32)rows,8,sizeof(ProcessInfoV2),0};
      require(ListProcesses(&list)==S_OK,"scheduler list");
      for(u32 i=0;i<3;++i) {
        auto info=details(pidOf(children[i]));
        require(info.scheduling_class==SCHED_CLASS_USER && info.scheduling_levels==4 && info.scheduling_level<4,"feedback ABI range");
        lowered[i]=lowered[i] || info.scheduling_level>0;
        bool found=false; for(u32 n=0;n<list.count;++n) if(rows[n].pid==info.pid) { found=true; require(rows[n].scheduling_class==info.scheduling_class,"list class"); }
        require(found,"child visible in same session");
      }
    }
    require(lowered[0] && lowered[1] && lowered[2],"CPU, yield and short-sleep all demote");
    struct { u32 bytes[38]; u32 sentinel; } old{};
    old.bytes[0]=152; old.bytes[1]=2; old.sentinel=0x12345678;
    require(api(SYS_PROCESS_INFO,pidOf(children[0]),(u32)&old,152)==S_OK && old.bytes[1]==2 && old.sentinel==0x12345678,"old info prefix bounded");
    struct { u8 bytes[152*8]; u32 sentinel; } oldList{}; oldList.sentinel=0x12345678;
    ProcessList list{sizeof(list),2,(u32)oldList.bytes,8,152,0};
    require(ListProcesses(&list)==S_OK && list.count==4 && oldList.sentinel==0x12345678,"old list stride bounded");
    for(auto handle:children) { TestCancel(handle); done(handle); }
    return 0;
  }
  if (streq(mode,"/p16-scheduling")) {
    const int control=TerminalCreate(80,25); require(control>0,"scheduler session");
    const int root=session(control,"/p16-sched-root"); const auto result=done(root);
    require(result.reason==PROCESS_EXITED && !result.code,"scheduler field assertions"); Close(control);
    Log("SCHED FIELDS PASS\n"); return 0;
  }

  if (streq(mode, "/p16-park")) {
    require(QueryCliInfo(&cli) == S_OK, "job Shell streams");
    ProcessCreateSpec spec{};
    spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
    spec.job = PROCESS_NEW_JOB; spec.image_directory = StartBootDirectory();
    spec.path = (u32)"missing.snx"; u32 pid = 0;
    require(CreateProcess(&spec, &pid) == S_NOTFOUND && !pid, "release failed job reservation");
    spec.path = (u32)"hello.snx";
    PipePair pipe{};
    require(PipeCreate(64, &pipe) == S_OK, "job pipe");
    spec.in = pipe.write; spec.out = cli.out; spec.err = cli.err;
    require(CreateProcess(&spec, &pid) == S_BADHANDLE && !pid, "wrong stdin direction");
    spec.in = pipe.read;
    int leader = CreateProcess(&spec, &pid);
    require(leader > 0 && pid, "park mixed-stream leader");
    u32 ignored = 0;
    require(CreateProcess(&spec, &ignored) == S_BUSY && !ignored, "one pending job");
    Yield(3);
    ProcessCompletion result{};
    require(GetProcessResult(leader, &result) == S_AGAIN && details(pid).state == PROCESS_STATE_WAITING,
            "unstarted leader cannot execute hello");
    require(ManageProcess(pid) == S_OK && done(leader).reason == PROCESS_CANCELED, "cancel parked leader");
    Close(pipe.read); Close(pipe.write);
    return 0;
  }
  if (streq(mode, "/p16-spin")) { for (;;) { Yield(1); } }
  if (mode[0] == '/' && mode[5] == 'd' && mode[6] == ':') {
    u32 pid = 0; for (u32 i = 7; mode[i]; ++i) { pid = pid * 10 + (u32)(mode[i] - '0'); }
    require(ManageProcess(pid) == S_DENIED, "sibling cannot cancel");
    ProcessInfoV2 info{sizeof(info), 2}; require(ProcessDetails(pid, &info) == S_DENIED, "sibling cannot inspect"); return 0;
  }
  if (streq(mode, "/p16-cpu")) { return compute(nullptr); }
  if (streq(mode, "/p16-kernel")) {
    u32 begin = StreamTicks();
    while (StreamTicks() - begin < 20) {
      void* memory = (void*)AnonMap(4 * 1024 * 1024); require(AnonMapStatus((u32)memory) == S_OK, "kernel workload mapping");
      require(AnonUnmap(memory) == S_OK, "kernel workload release");
    }
    return 0;
  }
  if (streq(mode, "/p16-thread-time")) {
    int thread = sino::thread::create(compute, nullptr); ThreadResult result;
    require(thread > 0 && sino::thread::join(thread, &result, 1000) == S_OK, "retired worker time"); return 0;
  }
  if (streq(mode, "/p16-tree")) { auto result = done(child("/p16-cpu")); require(result.cpu_us > 20000, "child execution"); return 0; }
  if (streq(mode, "/p16-fraction")) {
    u32 tick = StreamTicks(); while (StreamTicks() == tick) {};
    const u64 begin = clock(); tick = StreamTicks(); while (StreamTicks() - tick < 4) {};
    const u64 fraction = (clock() - begin) >> 3;
    for (u32 i = 0; i < 60; ++i) { Yield(1); const u64 start = clock(); while (clock() - start < fraction) {} }
    return 0;
  }
  if (streq(mode, "/p16-session-hold") || streq(mode, "/p16-session-orphan")) {
    require(QueryCliInfo(&cli) == S_OK, "session startup");
    int handle = child("/p16-spin"); u32 pid = pidOf(handle);
    require(StreamWrite(cli.out, &pid, sizeof(pid)) == sizeof(pid), "publish descendant");
    Close(handle);
    if (streq(mode, "/p16-session-hold")) { for (;;) { Yield(1); } }
    return 0;
  }
  if (streq(mode, "/p16-visible")) {
    Yield(10); static ProcessInfoV2 rows[64];
    ProcessList list{sizeof(list), 2, (u32)rows, 64, sizeof(ProcessInfoV2), 0};
    require(ListProcesses(&list) == S_OK && list.count == 1 && rows[0].session, "one visible session member"); return 0;
  }
  if (streq(mode, "/p16-args")) {
    require(QueryCliInfo(&cli) == S_OK && cli.version == CLI_INFO_VERSION && cli.argc == 2 && cli.argv_bytes == 3072,
      "maximum packed arguments delivered");
    for (u32 i = cli.offsets[1]; i < 3071; ++i) { require(cli.bytes[i] == 'X', "argument suffix intact"); }
    require(!cli.bytes[3071], "maximum argument terminator"); return 0;
  }
  if (streq(mode, "/p16-submit")) {
    static char bytes[3072];
    copy(bytes, "/p16-args");
    u32 offsets[] = {0, strlen(bytes)+1};
    for (u32 i=offsets[1]; i<3071; ++i) bytes[i]='X';
    ProcessCreateSpec s{};
    s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT; s.job=PROCESS_NEW_JOB;
    s.path=(u32)"probe.snx"; s.image_directory=StartBootDirectory();
    s.argc=2; s.argv_bytes=sizeof(bytes); s.argv=(u32)bytes; s.offsets=(u32)offsets;
    u32 pid=0; int h=CreateProcess(&s,&pid);
    ProcessCompletion result{};
    require(h>0 && ContinueJob(pid,PROCESS_FOREGROUND)==S_OK && WaitJob(h,&result,500)==S_OK &&
            result.reason==PROCESS_EXITED && !result.code && Close(h)==S_OK,"maximum job arguments");
    return 0;
  }
  if (streq(mode, "/p16-buffer")) {
    require(QueryCliInfo(&cli) == S_OK, "buffer startup");
    require(TerminalMode(TerminalCurrent(), 0) == S_OK, "raw input");
    for (u32 i = 0; i < 3072; ++i) { buffer[i] = (u8)('a' + i % 26); }
    require(StreamWrite(cli.out, buffer, 3072) == 3072, "output exceeds one screen");
    u32 total = 0;
    while (total < 3072) {
      int bytes = StreamReadBlocking(cli.in, buffer + total, 3072 - total, 500);
      require(bytes > 0, "long input progress"); total += (u32)bytes;
    }
    for (u32 i = 0; i < 3072; ++i) { require(buffer[i] == (u8)('a' + i % 26), "input bytes intact"); }
    return 0;
  }
  if (streq(mode, "/p16-authority")) {
    int victim = child("/p16-spin"); char argument[40]; copy(argument, "/p16-d:"); number(pidOf(victim), argument + 7);
    auto result = done(child(argument)); require(result.reason == PROCESS_EXITED && !result.code, "sibling denial");
    require(TestCancel(victim) == S_OK, "parent cancellation"); require(done(victim).reason == PROCESS_CANCELED, "cancel result");
  } else if (streq(mode, "/p16-observer")) {
    int victim = child("/p16-spin"); u32 pid = pidOf(victim);
    int observer = api(SYS_DUP, victim, PROCESS_WAIT, 0);
    require(observer > 0 && api(SYS_DUP, victim, 2, 0) == S_BADHANDLE, "completion has no cancellation authority");
    Close(victim); require(ManageProcess(pid) == S_OK, "parent authority independent of handle");
    require(done(observer).reason == PROCESS_CANCELED, "observer still waits");
  } else if (streq(mode, "/p16-session") || streq(mode, "/p16-orphan")) {
    const bool orphan = streq(mode, "/p16-orphan"); int control = TerminalCreate(80, 25);
    require(control > 0, "new session"); int root = session(control, orphan ? "/p16-session-orphan" : "/p16-session-hold");
    const u32 descendant = readPid(control);
    if (orphan) {
      require(done(root).reason == PROCESS_EXITED, "parent exited");
      require(details(descendant).parent_pid == 0, "orphan adopted by kernel");
    }
    require(Close(control) == S_OK, "end complete session");
    if (!orphan) { require(done(root).reason == PROCESS_CANCELED, "root canceled"); }
    absent(descendant);
  } else if (streq(mode, "/p16-list")) {
    int one = TerminalCreate(80, 25), two = TerminalCreate(80, 25); require(one > 0 && two > 0, "two sessions");
    int first = session(one, "/p16-visible"), second = session(two, "/p16-visible");
    require(details(pidOf(first)).session != details(pidOf(second)).session, "unique session identities");
    ProcessInfoV2 row; ProcessList list{sizeof(list), 2, (u32)&row, 1, sizeof(row), 0};
    require(ListProcesses(&list) == S_OK && !list.count, "sessionless untrusted caller has no global list");
    require(!done(first).code && !done(second).code, "session lists isolated"); Close(one); Close(two);
  } else if (streq(mode, "/p16-account")) {
    auto user = done(child("/p16-cpu")), kernel = done(child("/p16-kernel")), thread = done(child("/p16-thread-time"));
    require(user.cpu_us > 20000 && user.user_us > 0 && kernel.cpu_us > 0 && kernel.system_us > 0 && thread.cpu_us > 20000,
      "running and retired thread execution charged");
    require(user.user_us + user.system_us == user.cpu_us && kernel.user_us + kernel.system_us == kernel.cpu_us,
      "sampled split sums to precise total");
  } else if (streq(mode, "/p16-children")) {
    auto result = done(child("/p16-tree")); require(result.reason == PROCESS_EXITED && !result.code && result.children_us > 20000, "child CPU accounting boundary");
  } else if (streq(mode, "/p16-info")) {
    int target = child("/p16-spin"); u32 pid = pidOf(target);
    struct { ProcessInfoV2 info; u32 tail[2]; } extended{};
    extended.info.size = sizeof(extended); extended.info.version = 2; extended.tail[0] = 0x12345678;
    require(ProcessDetails(pid, &extended.info) == S_OK && extended.info.size == sizeof(ProcessInfoV2) && extended.tail[0] == 0x12345678,
      "forward size negotiation leaves tail");
    ProcessInfoV2 info{sizeof(info), 1}; require(ProcessDetails(pid, &info) == S_INVALID, "unknown info version");
    info.size = 151; info.version = 2; require(ProcessDetails(pid, &info) == S_INVALID, "short info prefix");
    require(extended.info.stack_reserved >= 16384 && extended.info.image_bytes > 0 && extended.info.resident_pages > 0, "VMA-derived segments");
    TestCancel(target); done(target);
  } else if (streq(mode, "/p16-subtick")) {
    int target = child("/p16-fraction"); Yield(30);
    require(details(pidOf(target)).cpu_us > 40000, "subtick activations counted in active info");
    auto result = done(target); require(result.cpu_us > 100000, "subtick total retained");
  } else if (streq(mode, "/p16-execute")) {
    int image = StartBootDirectory(); int attenuated = api(SYS_DUP, image, FS_READ | FS_LOOKUP | FS_DELEGATE, 0);
    require(attenuated > 0, "attenuated image directory");
    ProcessCreateSpec spec{}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
    spec.image_directory = attenuated; spec.path = (u32)"hello.snx"; u32 pid = 0;
    require(CreateProcess(&spec, &pid) == S_BADHANDLE && api(SYS_DUP, attenuated, FS_READ | FS_LOOKUP | FS_EXECUTE, 0) == S_BADHANDLE,
      "execute cannot be invented or bypassed");
    require(GrantDirectory("/home/user", FS_LOOKUP | FS_EXECUTE) == S_DENIED &&
      GrantDirectory("/boot", FS_LOOKUP | FS_EXECUTE) == S_DENIED, "ambient grant cannot manufacture execute");
    int execute = api(SYS_DUP, image, FS_LOOKUP | FS_EXECUTE, 0);
    require(execute > 0, "execute-only image source");
    spec.image_directory = execute;
    int hello = CreateProcess(&spec, &pid);
    require(hello > 0 && pid && done(hello).code == 42, "hello without inherited directories");
    pid = 0;
    spec.boot_directory = execute; spec.boot_rights = FS_LOOKUP;
    require(CreateProcess(&spec, &pid) == S_BADHANDLE && !pid, "delegation requires DELEGATE");
    spec.boot_directory = attenuated; spec.boot_rights = FS_LOOKUP | FS_EXECUTE;
    require(CreateProcess(&spec, &pid) == S_BADHANDLE && !pid, "delegation cannot add EXECUTE");
    spec.boot_rights = FS_LOOKUP | FS_READ;
    hello = CreateProcess(&spec, &pid);
    require(hello > 0 && pid && done(hello).code == 43, "hello receives only delegated subset");
    Close(execute); Close(attenuated);
  } else if (streq(mode, "/p16-arguments")) {
    static char arguments[3073]; copy(arguments, "/p16-args"); u32 offsets[2] = {0, strlen(arguments) + 1};
    for (u32 i = offsets[1]; i < 3071; ++i) { arguments[i] = 'X'; }
    int target = TestCreate("/boot/probe.snx", 2, 3072, arguments, offsets);
    require(target > 0 && !done(target).code, "3072 byte direct create");
    require(TestCreate("/boot/probe.snx", 2, 3073, arguments, offsets) == S_INVALID, "3073 bytes rejected");
    int control = TerminalCreate(80, 25); int root = session(control, "/p16-submit");
    require(TestCreate("/boot/probe.snx",0,0,nullptr,nullptr,0,0,0,0,0,false,control,1)==S_INVALID,
            "retired request id rejected");
    require(!done(root).code, "long command delivered once"); Close(control);
  } else if (streq(mode, "/p16-buffers")) {
    int control = TerminalCreate(80, 25); int root = session(control, "/p16-buffer");
    const u32 begin = StreamTicks(); int count;
    while ((count = TerminalDrain(control, buffer, sizeof(buffer))) == S_AGAIN) { require(StreamTicks() - begin < 300, "large output"); Yield(1); }
    require(count == 3072, "output buffer exceeds screen");
    for (u32 i = 0; i < 3072; ++i) { require(buffer[i] == (u8)('a' + i % 26), "output bytes intact"); }
    for (u32 i = 0; i < 3072; i += 256) { require(TerminalFeed(control, TERM_TEXT, buffer + i, 256, 0) == S_OK, "input exceeds old capacity"); }
    require(!done(root).code, "large input delivered"); Close(control);
  } else if (streq(mode, "/p16-foreground")) {
    struct Extended { ProcessCreateSpec spec; u32 tail; } ext{};
    auto& s = ext.spec;
    s.version = 1; s.policy = PROCESS_STRICT; s.image_directory = StartBootDirectory();
    s.path = (u32)"hello.snx"; u32 pid = 0;
    s.size = 72;
    int h = CreateProcess(&s, &pid);
    require(h > 0 && done(h).code == 42, "legacy create prefix");
    s.size = 76;
    h = CreateProcess(&s, &pid);
    require(h > 0 && done(h).code == 42, "job prefix remains explicit");
    s.size = sizeof(s); s.startup_flags = 1; pid = 0;
    require(CreateProcess(&s,&pid)==S_INVALID && !pid,"reserved startup bit");
    s.startup_flags = INHERIT_FS;
    require(CreateProcess(&s,&pid)==S_NOTFOUND && !pid,"no ambient context");
    s.directory=1;
    require(CreateProcess(&s,&pid)==S_INVALID && !pid,"explicit and inherited roots conflict");
    s.directory=0; s.startup_flags=0;
    s.size = sizeof(ext);
    h = CreateProcess(&s, &pid);
    require(h > 0 && done(h).code == 42, "zero extension");
    pid = 0; ext.tail = 1;
    require(CreateProcess(&s, &pid) == S_INVALID && !pid, "reject nonzero extension");
    s.size = sizeof(s); s.job = PROCESS_NEW_JOB;
    require(CreateProcess(&s, &pid) == S_DENIED && !pid, "only registered Shell creates jobs");
    int parked = TerminalCreate(80, 25);
    auto parkedResult = done(session(parked, "/p16-park"));
    require(parkedResult.reason == PROCESS_EXITED && !parkedResult.code, "parked creation checks");
    Close(parked);
    int control = TerminalCreate(80, 25), target = session(control, "/p16-spin");
    TerminalInfo info; require(TerminalGetInfo(control, &info) == S_OK && info.foreground == pidOf(target), "creation binds the foreground job");
    Close(control); require(done(target).reason == PROCESS_CANCELED, "attached session hangs up");
  } else { require(false, "unknown test mode"); }
  Log("PROCESS MANAGEMENT PASS "); Log(mode); Log("\n"); return 0;
}
}
#endif
