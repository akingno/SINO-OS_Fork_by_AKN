#include "file_fixture.h"
#include "process_create.h"
#include "session_create.h"
#include "interactive.h"
#include "stream.h"

static constexpr char quota_gate[] = "/home/user/.brokerqa-process-quota";

static void require(int yes, const char* why) {
  if (!yes) {
    Log("INTERACTIVE SELFTEST FAIL: ");
    Log(why);
    Log("\n");
    Exit(1);
  }
}
static InteractiveSpec spec(u32 program, u32 id, const char* arg) {
  static InteractiveSpec s;
  memset(&s, 0, sizeof(s));
  s.size = sizeof(s);
  s.version = 1;
  s.program = program;
  s.id = id;
  s.argc = 1;
  s.bytes = strlen(arg) + 1;
  copy(s.argv, arg);
  return s;
}
static void output(CliInfo* c, const char* text) {
  u32 n;
  require(StreamWriteAllFor(c->out, text, strlen(text), 200, &n) == 0,
          "session output");
}
static int hold_process_slot() {
  const u32 start = StreamTicks();
  char gate[16];
  int status;
  while ((status = TestRead(quota_gate, gate, sizeof(gate))) >= 0 && StreamTicks() - start < 1000) {
    Yield(5);
  }
  require(status == S_NOTFOUND, "process quota gate removed");
  return 0;
}
enum { GSH_SMOKE, GSH_HOLD_RESULT, GSH_REJECT_START, GSH_HANGUP,
       GSH_SLEEP_ZERO, GSH_SLEEP_SEGMENTED, GSH_RECLAIM };
static void check_sleep(int scenario, int child, u32 started) {
  SystemInfo info;
  require(QuerySystemInfo(&info) == S_OK && info.ticks_hz, "query sleep clock");
  ProcessCompletion completed;
  if (scenario == GSH_SLEEP_SEGMENTED) {
    Log("SHELL SLEEP WAIT\n");
    require(ProcessWaitFor(child, &completed, 12 * info.ticks_hz) == S_OK &&
            StreamTicks() - started >= 11 * info.ticks_hz,
            "segmented sleep completes at the requested deadline");
    Log("SHELL SLEEP WAKE\n");
  } else {
    require(ProcessWaitFor(child, &completed, info.ticks_hz) == S_OK,
            "zero sleep completes immediately");
  }
  require(completed.reason == PROCESS_EXITED && !completed.code, "sleep exits successfully");
}
static int gsh_smoke(int scenario) {
  int term = TerminalCreate(120, 25);
  u32 rights = FS_READ | FS_LOOKUP | FS_ENUM;
  int dir = GrantDirectory("/home/user", rights | FS_DELEGATE);
  static InteractiveSpec root = spec(IX_SHELL, 0, "shell");
  root.rights = rights;
  int shell = TestSessionStart(term, &root, dir, 0);
  require(term > 0 && dir > 0 && shell > 0, "headless gsh launch");
  const bool testing_sleep = scenario == GSH_SLEEP_ZERO || scenario == GSH_SLEEP_SEGMENTED;
  const char* command = "echo shell-ok\n";
  if (testing_sleep) {
    command = scenario == GSH_SLEEP_ZERO ? "sleep 0\n" : "sleep 11\n";
  }
  if (scenario == GSH_RECLAIM) { command = "sleep 11\n"; }
#ifdef SINO_EXT2_CANDIDATE
  if(testing_sleep||scenario==GSH_RECLAIM){command=scenario==GSH_SLEEP_ZERO?"echo probe-wait-zero\n":"echo probe-wait-11\n";}
#endif
  const u32 command_bytes = strlen(command);
  const char* marker = testing_sleep ? "" : scenario == GSH_REJECT_START ? "start failed " : "shell-ok\n";
  u32 marker_bytes = strlen(marker);
  u32 sent = 0, matched = 0, begin = StreamTicks();
  int ready = 0, child = 0, finished = 0, prompt_after = 0, hangup_observed = 0;
  while (StreamTicks() - begin < 500 && !prompt_after) {
    char bytes[128];
    int n = TerminalDrain(term, bytes, sizeof(bytes));
    require(n >= 0 || n == S_AGAIN, "headless drain");
    for (int i = 0; i < n && matched < marker_bytes; i++)
      matched = bytes[i] == marker[matched] ? matched + 1 : (bytes[i] == marker[0]);
    TerminalEdit edit;
    int status = TerminalCall(TERM_EDIT_VIEW, term, &edit, sizeof(edit), 0, 0);
    if (status == S_OK) {
      require(TerminalCall(TERM_EDIT_ACK, term, 0, 0, edit.serial, 0) == S_OK,
              "headless edit acknowledgement");
      ready = 1;
      prompt_after = finished && matched == marker_bytes && streq(edit.text, "gsh:/ $ ");
    } else require(status == S_AGAIN, "headless edit query");
    if (ready && sent < command_bytes) {
      status = TerminalFeed(term, TERM_TEXT, command + sent, 1, 0);
      if (status == S_OK) sent++;
      else require(status == S_AGAIN, "headless input backpressure");
    }
    if (child > 0) {
      if (scenario == GSH_HOLD_RESULT) {
        ProcessCompletion completed;
        require(ProcessWaitFor(child, &completed, 300) == S_OK &&
                completed.reason == PROCESS_EXITED && !completed.code, "wait for echo worker");
        Log("SHELL WAIT HOLD\n");
        Yield(100);
        Log("SHELL WAIT RELEASE\n");
        scenario = GSH_SMOKE;
      }
      status = InteractiveFinish(term, child);
      if (status == S_OK) {
        require(Close(child) == S_OK, "headless worker cleanup");
        child = 0;
        finished = 1;
      } else require(status == S_AGAIN, "headless worker result");
    } else if (!finished) {
      static InteractiveSpec request;
      status = TestSessionRequest(term, &request);
      if (status == S_OK) {
        require(request.program == IX_COMMAND && request.id && !request.rights,
                "headless gsh routes command to strict worker");
        if (scenario == GSH_HANGUP) {
          Yield(4);
          require(TerminalFeed(term, TERM_HANGUP, 0, 0, 0) == S_OK, "hang up a pending broker request");
          ProcessCompletion completed;
          require(ProcessWaitFor(shell, &completed, 100) == S_OK &&
                  completed.reason == PROCESS_CANCELED && completed.code == 0,
                  "hangup cancels every session member including Shell");
          hangup_observed = 1;
          break;
        }
        const u32 started = StreamTicks();
        const char* testImage=nullptr;
#ifdef SINO_EXT2_CANDIDATE
        if(testing_sleep||scenario==GSH_RECLAIM){testImage="brokerqa.snx";}
#endif
        child = TestSessionStart(term, &request, scenario == GSH_REJECT_START ? dir : 0, 1,testImage);
        if (scenario == GSH_REJECT_START) {
          require(child == S_DENIED, "headless broker rejects unauthorized grant");
          finished = 1;
        } else {
          require(child > 0, "headless command worker launch");
          if (scenario == GSH_RECLAIM) {
            Log("SHELL RECLAIM READY\n");
            ProcessCompletion commandResult, shellResult;
            require(ProcessWaitFor(child, &commandResult, 500) == S_OK &&
                    GetProcessResult(shell, &shellResult) == S_AGAIN && commandResult.reason == PROCESS_KILLED && commandResult.detail == PROCESS_DETAIL_OOM,
                    "reclaim command without ending Shell");
            require(InteractiveFinish(term, child) == S_OK, "reclaimed job gives foreground back");
            require(Close(child) == S_OK && Close(term) == S_OK &&
                    ProcessWaitFor(shell, &shellResult, 500) == S_OK && Close(shell) == S_OK && Close(dir) == S_OK,
                    "session close after isolated command reclaim");
            Log("SHELL RECLAIM PASS\n");
            return 0;
          }
          if (testing_sleep) {
            check_sleep(scenario, child, started);
            begin = StreamTicks();
          }
        }
      } else require(status == S_AGAIN, "headless worker request");
    }
    Yield(1);
  }
  require(hangup_observed || prompt_after, "gsh reaches the expected final state");
  require(Close(term) == S_OK && Close(shell) == S_OK && Close(dir) == S_OK,
          "headless gsh resources released");
  if (!testing_sleep) {
    Log(scenario == GSH_HANGUP ? "SHELL WAIT HANGUP PASS\n" : "SHELL PASS\n");
  }
  return 0;
}
#ifdef SINO_EXT2_CANDIDATE
#include "../development/ext2-startup/shell.h"
static const volatile u8 ext2LoaderPayload[70000]={0x52};
#endif
int main(void) {
#ifdef SINO_EXT2_CANDIDATE
  if(streq(Arguments(),"ext2-interrupt")||streq(Arguments(),"ext2-recovered")){return ext2_interrupted(streq(Arguments(),"ext2-recovered"));}
  if(streq(Arguments(),"ext2-loader-change")){return ext2_loader_change();}
  if(streq(Arguments(),"ext2-cp-change")||streq(Arguments(),"ext2-commit-failure")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-review")||streq(Arguments(),"ext2-cat-4096")||streq(Arguments(),"ext2-cat-4097")||streq(Arguments(),"ext2-cat-70000")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-perf")||streq(Arguments(),"ext2-cold")||streq(Arguments(),"ext2-perf-cold")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-copyqa")){static u8 bytes[65536];int n=TestRead("/boot/ext2qa.snx",bytes,sizeof(bytes));require(n>0&&TestWrite("/home/user/ext2qa.snx",bytes,(u32)n)==0&&TestSync()==0,"untrusted copy fixture");Log("EXT2 COPYQA PASS\n");return 0;}
  if(streq(Arguments(),"ext2-fallback")||streq(Arguments(),"ext2-mounted")){return ext2_mount_check(streq(Arguments(),"ext2-fallback"));}
  if(streq(Arguments(),"ext2-wide")){return ext2_wide_io();}
  if(streq(Arguments(),"ext2-shell")){require(ext2LoaderPayload[0]==0x52&&ext2LoaderPayload[69999]==0,"streamed image beyond 64 KiB");return ext2_shell();}
#endif

  StartInfo start;
  require(QueryStartInfo(&start) == 0, "startup policy");
  if (streq(Arguments(), "hold-process-slot")) { for (;;) { Yield(100); } }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-smoke"))
    return gsh_smoke(GSH_SMOKE);
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-reclaim")) {
    hold_process_slot();
    return gsh_smoke(GSH_RECLAIM);
  }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-wait")) {
    gsh_smoke(GSH_HOLD_RESULT);
    gsh_smoke(GSH_SLEEP_ZERO);
    gsh_smoke(GSH_SLEEP_SEGMENTED);
    Log("SHELL SLEEP PASS\n");
    return 0;
  }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-error"))
    return gsh_smoke(GSH_REJECT_START);
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-hangup"))
    return gsh_smoke(GSH_HANGUP);
  if (start.policy == PROCESS_STRICT) {
    CliInfo cli;
    require(QueryCliInfo(&cli) == 0, "atomic cli before first instruction");
#ifdef SINO_EXT2_CANDIDATE
    if(cli.argc==2&&streq(cli.bytes,"echo")&&(streq(cli.bytes+cli.offsets[1],"probe-wait-zero")||streq(cli.bytes+cli.offsets[1],"probe-wait-11"))){
      SystemInfo clock{};require(QuerySystemInfo(&clock)==S_OK&&clock.ticks_hz,"test worker clock");
      u32 duration=streq(cli.bytes+cli.offsets[1],"probe-wait-zero")?0:11*clock.ticks_hz,begin=StreamTicks();
      for(;;){u32 elapsed=StreamTicks()-begin;if(elapsed>=duration){break;}u32 remaining=duration-elapsed;Yield(remaining>1000?1000:remaining);}return 0;
    }
#endif
    int t = TerminalCurrent();
    require(t > 0, "atomic attachment");
    require(StreamWrite(cli.in, "x", 1) == S_DENIED &&
                StreamRead(cli.out, &start, 1) == S_DENIED,
            "role rights");
    require(api(SYS_DUP, t, 0, 0) == S_BADHANDLE,
            "zero rights duplicate rejected");
    int reduced = api(SYS_DUP, cli.out, 8, 0);
    require(reduced > 0, "reduced stream duplicate");
    require(TerminalWrite(reduced, "x", 1) == S_DENIED,
            "reduced rights cannot write");
    Close(reduced);
    require(TerminalMode(cli.out, 0) == S_DENIED,
            "stream cannot change terminal mode");

    int grant = StartDirectory();
    require(grant > 0, "startup directory bound atomically");
    require(OpenAt(grant, "../home/user", FS_READ, OPEN_DIRECTORY) < 0,
            "cannot escape root");
    require(OpenAt(grant, "x", FS_WRITE, OPEN_CREATE) == S_BADHANDLE ||
                OpenAt(grant, "x", FS_WRITE, OPEN_CREATE) == S_DENIED,
            "read-only directory attenuation");
    if (streq(cli.bytes, "worker")) {
      require(cli.argc == 3 && !cli.bytes[cli.offsets[1]] &&
                  streq(cli.bytes + cli.offsets[2], "你好"),
              "argv boundaries and UTF-8");
      output(&cli, "G2 child output\n");
      return 7;
    }
    if (streq(cli.bytes, "fault")) {
      __asm__ volatile("ud2");
    }
    if (streq(cli.bytes, "spin")) {
      output(&cli, "G2 worker waiting\n");
      for (;;)
        Yield(1);
    }
    int automatic = streq(cli.bytes, "auto") || streq(cli.bytes, "auto-fail") ||
                    streq(cli.bytes, "auto-spin");
    require(TerminalMode(t, 0) == S_OK, "root edits in raw mode");
    u32 id = 0;
    output(&cli, "G2 ready\n");
    for (;;) {
      char line[32];
      int n = 3;
      if (!automatic) {
        for (;;) {
          TerminalEvent event;
          while (TerminalNextEvent(t, &event) == 0)
            if (event.type == TERM_KEY && event.value == 3) {
              output(&cli, "\nG2 interrupt\nG2 ready\n");
            }
          n = StreamRead(cli.in, line, 31);
          if (n != S_AGAIN)
            break;
          Yield(1);
        }
      }
      if (n == 0 || n == S_CLOSED)
        return 0;
      require(n > 0, "shell input");
      line[n] = 0;
      TerminalEvent e;
      while (TerminalNextEvent(t, &e) == 0)
        if (e.type == TERM_KEY && e.value == 3)
          output(&cli, "G2 interrupt\n");
      const char* mode =
          (automatic && !streq(cli.bytes, "auto-spin")) || streq(line, "go\n")
              ? "worker"
          : streq(line, "fault\n") ? "fault"
                                   : "spin";
      static InteractiveSpec s = spec(2, ++id, mode);
      s.rights = FS_READ | FS_LOOKUP;
      s.argc = 3;
      s.offsets[1] = s.bytes;
      s.argv[s.bytes++] = 0;
      s.offsets[2] = s.bytes;
      copy(s.argv + s.bytes, "你好");
      s.bytes += 7;
      require(InteractiveSubmit(t, &s) == 0, "typed intent");
      require(InteractiveSubmit(t, &s) == S_BUSY, "single request quota");
      InteractiveResult result;
      u32 began = StreamTicks();
      int status;
      while ((status = InteractiveResultRead(t, id, &result)) == S_AGAIN &&
             StreamTicks() - began < 1000) {
        char byte;
        int read = TerminalRead(t, &byte, 1);
        if (read == S_DENIED) {
          require(TerminalWrite(t, "x", 1) == S_DENIED,
                  "background output denied");
          require(TerminalMode(t, 0) == S_DENIED, "background mode denied");
        }
        Yield(1);
      }
      require(status == 0 && result.id == id,
              "request identity and completion");
      require(InteractiveResultRead(t, id, &result) == S_NOTFOUND,
              "consume result once");
      if (!result.status)
        require(result.completion.pid > 0, "typed final completion");
      output(&cli, "G2 restored\n");
      if (automatic && streq(cli.bytes, "auto-fail")) { Yield(100); }
      if (automatic)
        return streq(cli.bytes, "auto-fail")
                   ? (result.status == S_LIMIT ? 0 : 1)
                   : (result.status ? 1 : 0);
      output(&cli, "G2 ready\n");
    }
  }
  int a = TerminalCreate(80, 25), b = TerminalCreate(80, 25);
  require(a > 0 && b > 0, "two controls");
  int dir =
      GrantDirectory("/boot", FS_READ | FS_LOOKUP | FS_ENUM | FS_DELEGATE);
  require(dir > 0, "directory grant");
  static InteractiveSpec s = spec(1, 0, "auto");
  s.rights = FS_READ | FS_LOOKUP;
  int shell[2] = {TestSessionStart(a, &s, dir, 0),
                  TestSessionStart(b, &s, dir, 0)};
  require(shell[0] > 0 && shell[1] > 0, "atomic interactive start");
  static InteractiveSpec bad = s;
  bad.offsets[0] = 1;
  require(TestSessionStart(a, &bad, dir, 0) < 0, "second root rejected");
  int control[2] = {a, b}, child[2] = {0, 0};
  u32 begin = StreamTicks();
  while ((!child[0] || !child[1]) && StreamTicks() - begin < 300) {
    for (int i = 0; i < 2; i++) {
      static InteractiveSpec q;
      int r = TestSessionRequest(control[i], &q);
      if (r == 0) {
        require(!child[i] && q.id == 1, "owned request");
        require(TestSessionRequest(control[1 - i], &bad) == 0 ||
                    TestSessionRequest(control[1 - i], &bad) == S_AGAIN,
                "other request independent");
        static InteractiveSpec altered = q;
        altered.id++;
        require(TestSessionStart(control[i], &altered, dir, 1) == S_NOTFOUND,
                "unknown request rejected");
        require(InteractiveResultRead(control[1 - i], 1,
                                      (InteractiveResult*)&altered) == S_DENIED,
                "controller cannot consume shell result");
        child[i] = TestSessionStart(control[i], &q, dir, 1);
        require(child[i] > 0, "broker launch");
        require(TestSessionStart(control[i], &q, dir, 1) == S_BUSY,
                "replay rejected");
      }
    }
    Yield(1);
  }
  require(child[0] > 0 && child[1] > 0, "two active jobs");
  for (int i = 0; i < 2; i++) {
    int r;
    begin = StreamTicks();
    while ((r = InteractiveFinish(control[i], child[i])) == S_AGAIN &&
           StreamTicks() - begin < 300)
      Yield(1);
    require(r == 0, "foreground restored before completion delivery");
    Close(child[i]);
    ProcessCompletion done;
    require(ProcessWaitFor(shell[i], &done, 300) == 0 &&
                done.reason == PROCESS_EXITED && !done.code,
            "root completed");
    Close(shell[i]);
    Close(control[i]);
  }

  int t = TerminalCreate(80, 25);
  s = spec(1, 0, "auto-fail");
  s.rights = FS_READ | FS_LOOKUP;
  int root = TestSessionStart(t, &s, dir, 0);
  require(root > 0, "rollback root");
  SystemInfo system;
  u32 fillers[62];
  require(QuerySystemInfo(&system) == S_OK && system.max_processes == 64,
          "process quota baseline");
  // Untracked fillers isolate process exhaustion from the parent's handle quota.

  for (u32 i = 2; i < system.max_processes; ++i) {
    int pid = TestDetached("/boot/brokerqa.snx", "hold-process-slot");
    require(pid > 0, "fill process table"); fillers[i - 2] = pid;
  }
  static InteractiveSpec request;
  begin = StreamTicks();
  while (TestSessionRequest(t, &request) == S_AGAIN &&
         StreamTicks() - begin < 300)
    Yield(1);
  TerminalInfo before, after;
  require(TerminalGetInfo(t, &before) == 0, "before failed start");
  require(TestSessionStart(t, &request, dir, 1) == S_LIMIT,
          "failed child start reports quota");
  require(TerminalGetInfo(t, &after) == 0 &&
              after.foreground == before.foreground &&
              after.mode == before.mode,
          "failed launch preserves foreground");
  ProcessCompletion result;
  require(ProcessWaitFor(root, &result, 300) == 0 && !result.code,
          "failed intent delivered once");
  Close(root);
  for (u32 pid : fillers) { require(ManageProcess(pid) == S_OK, "cancel quota filler"); }
  begin = StreamTicks();
  for (u32 pid : fillers) {
    ProcessInfoV2 info{sizeof(ProcessInfoV2), 2};
    while (ProcessDetails(pid, &info) != S_NOTFOUND) { require(StreamTicks() - begin < 1000, "quota filler cleanup"); Yield(1); }
  }
  Close(t);
  t = TerminalCreate(80, 25);
  s = spec(1, 0, "auto-fail");
  s.rights = FS_READ | FS_LOOKUP;
  root = TestSessionStart(t, &s, dir, 0);
  require(root > 0, "handle quota root");
  begin = StreamTicks();
  while (TestSessionRequest(t, &request) == S_AGAIN &&
         StreamTicks() - begin < 300)
    Yield(1);
  int held[24], used = 0;
  int event = api(SYS_EVENT_CREATE, 0, 0, 0);
  require(event > 0, "quota event");
  held[used++] = event;
  int duplicate;
  while ((duplicate = api(SYS_DUP, event, 1, 0)) > 0)
    held[used++] = duplicate;
  require(TestSessionStart(t, &request, dir, 1) == S_LIMIT,
          "parent handle exhaustion rollback");
  while (used)
    Close(held[--used]);
  require(ProcessWaitFor(root, &result, 300) == 0 && !result.code,
          "handle failure delivered");
  Close(root);
  Close(t);
  t = TerminalCreate(80, 25);
  s = spec(1, 0, "auto-spin");
  s.rights = FS_READ | FS_LOOKUP;
  root = TestSessionStart(t, &s, dir, 0);
  require(root > 0, "owned group root");
  begin = StreamTicks();
  while (TestSessionRequest(t, &request) == S_AGAIN &&
         StreamTicks() - begin < 300)
    Yield(1);
  int job = TestSessionStart(t, &request, dir, 1);
  require(job > 0, "owned group child");
  int copy = api(SYS_DUP, t, 1, 0);
  require(copy > 0, "duplicate controller");
  Close(t);
  require(GetProcessResult(root, &result) == S_AGAIN,
          "remaining controller retains group");
  Close(copy);
  require(ProcessWaitFor(root, &result, 300) == 0 &&
              result.reason == PROCESS_CANCELED,
          "last controller cancels root");
  Close(root);
  require(ProcessWaitFor(job, &result, 300) == 0 &&
              result.reason == PROCESS_CANCELED,
          "last controller cancels child");
  Close(job);
  Close(dir);
  Log("INTERACTIVE SUITE PASS\n");
  return 0;
}
