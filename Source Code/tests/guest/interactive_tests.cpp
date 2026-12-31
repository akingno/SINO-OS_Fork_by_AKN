#include "file_fixture.h"
#include "process_create.h"
#include "session_create.h"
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
static u32 rootPid;
static int startRoot(int control,int directory,const char* arg) {
  return TestSpawnRoot(control,directory,FS_READ|FS_LOOKUP|FS_DELEGATE|FS_EXECUTE,"boot/brokerqa.xqtb",arg,&rootPid);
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
enum { PVSH_SMOKE, PVSH_HOLD_RESULT, PVSH_REJECT_START, PVSH_HANGUP,
       PVSH_SLEEP_ZERO, PVSH_SLEEP_SEGMENTED, PVSH_RECLAIM, PVSH_HELLO };
static int pvsh_smoke(int scenario) {
  int term = TerminalCreate(120, 25);
  u32 rights = scenario == PVSH_HELLO ? FS_WORKSPACE_RIGHTS : FS_READ | FS_LOOKUP | FS_ENUM;
  int dir = GrantDirectory("/home/user", rights | FS_DELEGATE);
  if (scenario == PVSH_HELLO) {
    int sub = OpenAtV2(dir,"cwd-test",FS_LOOKUP,OPEN_CREATE|OPEN_DIRECTORY|OPEN_EXCLUSIVE);
    require(sub>0 && !Close(sub),"working directory fixture");
  }
  if (scenario == PVSH_REJECT_START) require(TestWrite("/home/user/x","x",1)==0,"noexec fixture");
  int shell = TestSpawnRoot(term,StartDirectory(),rights|FS_DELEGATE|FS_EXECUTE,"boot/pvsh.xqtb","shell");
  require(term > 0 && dir > 0 && shell > 0, "headless pvsh launch");
  TerminalInfo initial{};
  require(TerminalGetInfo(term,&initial)==S_OK && initial.foreground,"root foreground");
  const bool testing_sleep = scenario == PVSH_SLEEP_ZERO || scenario == PVSH_SLEEP_SEGMENTED;
  const char* command = "echo shell-ok\n";
  const char* marker = "shell-ok\n";
  if (scenario == PVSH_HOLD_RESULT) command = "/boot/brokerqa.xqtb probe-hold\n";
  if (scenario == PVSH_REJECT_START) { command = "/boot/missing.xqtb\n"; marker = "not found "; }
  if (scenario == PVSH_HELLO) { command = "cd cwd-test\n"; marker = ""; }
  if (testing_sleep || scenario == PVSH_HANGUP || scenario == PVSH_RECLAIM) {
    command = scenario==PVSH_SLEEP_ZERO ? "/boot/brokerqa.xqtb echo probe-wait-zero\n" : "/boot/brokerqa.xqtb echo probe-wait-11\n";
    marker = scenario==PVSH_RECLAIM ? "ended: not enough memory" : "sleep done";
  }
  u32 command_bytes = strlen(command);
  u32 step = 0;
  u32 marker_bytes = strlen(marker);
  u32 sent = 0, matched = 0, begin = StreamTicks();
  int ready = 0, child = 0, finished = 0, prompt_after = 0, hangup_observed = 0;
  auto next = [&](const char* text, const char* expected) {
    command = text; marker = expected;
    command_bytes = strlen(command); marker_bytes = strlen(marker);
    sent = matched = finished = prompt_after = 0;
  };
  while (StreamTicks() - begin < (testing_sleep || scenario==PVSH_REJECT_START ? 1500u : 500u) && !prompt_after) {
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
      if (edit.action == 1 && sent == command_bytes) finished = 1;
      prompt_after = !edit.action && finished && matched == marker_bytes && streq(edit.text, scenario==PVSH_HELLO && step<3 ? "pvsh:~/cwd-test $ " : "pvsh:~ $ ");
      if (prompt_after && scenario == PVSH_HELLO) {
        ++step;
        if (step==1) next("/boot/hello-fixture.xqtb one two\n","hello one two\n");
        if (step==2) next("status\n","status code=42 ");
        if (step==3) next("cd -\n","");
      } else if (prompt_after && scenario == PVSH_REJECT_START) {
        // Repeat rejected launches in one Shell, then prove its job slot is reusable.
        ++step;
        if (step < 25) next("/boot/x\n", "not found ");
        else if (step == 25) next("status\n", "status code=127 ");
        else if (step == 26) next("/home/user/x\n", "execution denied ");
        else if (step == 27) next("status\n", "status code=126 ");
        else if (step == 28) next("/boot/hello-fixture.xqtb one two\n", "hello one two\n");
        else if (step == 29) next("status\n", "status code=42 ");
      }
    } else require(status == S_AGAIN, "headless edit query");
    if (ready && sent < command_bytes) {
      status = TerminalFeed(term, TERM_TEXT, command + sent, 1, 0);
      if (status == S_OK) sent++;
      else require(status == S_AGAIN, "headless input backpressure");
    }
    if (finished && !prompt_after) {
      TerminalInfo state{};
      require(TerminalGetInfo(term,&state)==S_OK, "inspect foreground");
      if (state.foreground && state.foreground != initial.foreground && !child) {
        child = 1;
        if (scenario == PVSH_HANGUP) {
          require(TerminalFeed(term, TERM_HANGUP, 0, 0, 0) == S_OK, "hang up foreground job");
          ProcessCompletion completed{};
          require(ProcessWaitFor(shell, &completed, 100) == S_OK &&
                  completed.reason == PROCESS_CANCELED, "hangup cancels Shell");
          hangup_observed = 1;
          break;
        }
        if (scenario == PVSH_RECLAIM) Log("SHELL RECLAIM READY\n");
        if (scenario == PVSH_HOLD_RESULT || scenario == PVSH_SLEEP_SEGMENTED) {
          // Let the controller sleep too, so host dispatch counters measure WaitJob.
          Yield(scenario == PVSH_HOLD_RESULT ? 100 : 500);
        }
      }
    }
    Yield(1);
  }
  if (scenario==PVSH_REJECT_START) require(TestRemove("/home/user/x",0)==0,"remove noexec fixture");
  if (scenario==PVSH_HELLO) require(step==4 && !RemoveAt(dir,"cwd-test",true),"released working directory");
  require(hangup_observed || prompt_after, "pvsh reaches the expected final state");
  require(Close(term) == S_OK && Close(shell) == S_OK && Close(dir) == S_OK,
          "headless pvsh resources released");
  if (scenario==PVSH_RECLAIM) Log("SHELL RECLAIM PASS\n");
  if (!testing_sleep) {
    Log(scenario == PVSH_HANGUP ? "SHELL WAIT HANGUP PASS\n" : "SHELL PASS\n");
  }
  return 0;
}
#include "ext2_shell_probe.h"
static const volatile u8 ext2LoaderPayload[70000]={0x52};
int main(void) {
  if(streq(Arguments(),"chain") || streq(Arguments(),"chain-save")) return ext2_shell(Arguments());
  if(streq(Arguments(),"edit-commit") || streq(Arguments(),"tee-commit") || streq(Arguments(),"redirect") || streq(Arguments(),"redirect-failure")) return ext2_shell(Arguments());
  if(streq(Arguments(),"ext2-interrupt")||streq(Arguments(),"ext2-recovered")){return ext2_interrupted(streq(Arguments(),"ext2-recovered"));}
  if(streq(Arguments(),"ext2-loader-change")){return ext2_loader_change();}
  if(streq(Arguments(),"ext2-cp-change")||streq(Arguments(),"ext2-commit-failure")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-review")||streq(Arguments(),"ext2-cat-4096")||streq(Arguments(),"ext2-cat-4097")||streq(Arguments(),"ext2-cat-70000")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-perf")||streq(Arguments(),"ext2-cold")||streq(Arguments(),"ext2-perf-cold")){return ext2_shell(Arguments());}
  if(streq(Arguments(),"ext2-copyqa")){static u8 bytes[65536];int n=TestRead("/boot/fstest.xqtb",bytes,sizeof(bytes));require(n>0&&TestWrite("/home/user/fstest.xqtb",bytes,(u32)n)==0&&TestSync()==0,"untrusted copy fixture");Log("EXT2 COPYQA PASS\n");return 0;}
  if(streq(Arguments(),"ext2-fallback")||streq(Arguments(),"ext2-mounted")){return ext2_mount_check(streq(Arguments(),"ext2-fallback"));}
  if(streq(Arguments(),"ext2-wide")){return ext2_wide_io();}
  if(streq(Arguments(),"elf-shadow") || streq(Arguments(),"elf-hello") || streq(Arguments(),"elf-installed")) return ext2_shell(Arguments());
  if(streq(Arguments(),"dmesg")) return ext2_shell("dmesg");
  if(streq(Arguments(),"calc")) return ext2_shell("calc");
  if(streq(Arguments(),"ext2-shell")){require(ext2LoaderPayload[0]==0x52&&ext2LoaderPayload[69999]==0,"streamed image beyond 64 KiB");return ext2_shell();}

  StartInfo start;
  require(QueryStartInfo(&start) == 0, "startup policy");
  if (streq(Arguments(), "hold-process-slot")) { for (;;) { Yield(100); } }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-smoke"))
    return pvsh_smoke(PVSH_SMOKE);
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-reclaim")) {
    hold_process_slot();
    return pvsh_smoke(PVSH_RECLAIM);
  }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-wait")) {
    pvsh_smoke(PVSH_SMOKE);
    pvsh_smoke(PVSH_HOLD_RESULT);
    pvsh_smoke(PVSH_HELLO);
    pvsh_smoke(PVSH_SLEEP_ZERO);
    pvsh_smoke(PVSH_SLEEP_SEGMENTED);
    Log("SHELL SLEEP PASS\n");
    return 0;
  }
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-error"))
    return pvsh_smoke(PVSH_REJECT_START);
  if (start.policy == PROCESS_COMPAT && streq(Arguments(), "shell-hangup"))
    return pvsh_smoke(PVSH_HANGUP);
  if (start.policy == PROCESS_STRICT) {
    CliInfo cli;
    require(QueryCliInfo(&cli) == 0, "atomic cli before first instruction");
    if (cli.argc==2 && streq(cli.bytes,"/boot/brokerqa.xqtb") && streq(cli.bytes+cli.offsets[1],"probe-hold")) {
      Log("SHELL WAIT HOLD\n"); Yield(110); Log("SHELL WAIT RELEASE\n");
      output(&cli,"shell-ok\n"); return 0;
    }
    if(cli.argc==3&&streq(cli.bytes,"/boot/brokerqa.xqtb")&&streq(cli.bytes+cli.offsets[1],"echo")&&(streq(cli.bytes+cli.offsets[2],"probe-wait-zero")||streq(cli.bytes+cli.offsets[2],"probe-wait-11"))){
      SystemInfo clock{};require(QuerySystemInfo(&clock)==S_OK&&clock.ticks_hz,"test worker clock");
      u32 duration=streq(cli.bytes+cli.offsets[2],"probe-wait-zero")?0:11*clock.ticks_hz,begin=StreamTicks();
      if (duration) Log("SHELL SLEEP WAIT\n");
      for(;;){u32 elapsed=StreamTicks()-begin;if(elapsed>=duration){break;}u32 remaining=duration-elapsed;Yield(remaining>1000?1000:remaining);}
      require(StreamTicks()-begin >= duration && StreamTicks()-begin < duration+clock.ticks_hz,"sleep deadline");
      if (duration) Log("SHELL SLEEP WAKE\n");
      output(&cli,"sleep done"); return 0;
    }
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
                    streq(cli.bytes, "auto-spin") || streq(cli.bytes, "auto-handles");
    require(TerminalMode(t, 0) == S_OK, "root edits in raw mode");
    output(&cli, "G2 ready\n");
    for (;;) {
      char line[32]{};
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
          (automatic ? !streq(cli.bytes, "auto-spin") : streq(line, "go\n"))
              ? "worker"
          : streq(line, "fault\n") ? "fault"
                                   : "spin";
      char bytes[32]; copy(bytes,mode);
      u32 argEnd=strlen(mode)+1;
      u32 offsets[]={0,argEnd,argEnd+1}; bytes[argEnd]=0; copy(bytes+argEnd+1,"你好");
      ProcessCreateSpec s{};
      s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT; s.job=PROCESS_NEW_JOB;
      s.path=(u32)"boot/brokerqa.xqtb"; s.image_directory=StartDirectory();
      s.directory=grant; s.directory_rights=FS_LOOKUP|FS_READ;
      s.argc=3; s.argv=(u32)bytes; s.argv_bytes=argEnd+8; s.offsets=(u32)offsets;
      s.in=cli.in; s.out=cli.out; s.err=cli.err;
      u32 pid=0;
      TerminalInfo before{},after{};
      require(TerminalGetInfo(t,&before)==S_OK,"before launch");
      if (streq(cli.bytes,"auto-fail")) {
        // The controller loads 62 images from IDE before releasing this gate.
        char gate;
        require(StreamReadBlocking(cli.in,&gate,1,2000)==1 && gate=='X',"wait for table saturation");
      }
      if (streq(cli.bytes,"auto-handles")) {
        int event=api(SYS_EVENT_CREATE,0,0,0);
        require(event>0,"quota event");
        while (api(SYS_DUP,event,1,0)>0) {}
      }
      int h=CreateProcess(&s,&pid);
      if (streq(cli.bytes,"auto-fail") || streq(cli.bytes,"auto-handles")) {
        require(h==S_LIMIT && TerminalGetInfo(t,&after)==S_OK && before.mode==after.mode &&
                before.foreground==after.foreground,"quota rollback preserves foreground");
        return 0;
      }
      require(h>0,"direct command");
      u32 duplicate=0;
      int other=CreateProcess(&s,&duplicate);
      require(other>0 && duplicate!=pid,"second parked job");
      require(ContinueJob(pid,PROCESS_FOREGROUND)==S_OK,"foreground handoff");
      ProcessCompletion canceled{};
      require(!CancelJob(duplicate) && !WaitJob(other,&canceled,500) &&
              canceled.reason==PROCESS_CANCELED && !canceled.detail && !Close(other),"cancel independent parked job");
      ProcessCompletion result{};
      if (GetProcessResult(h,&result)==S_AGAIN && TerminalMode(t,0)==S_DENIED)
        require(TerminalWrite(t,"x",1)==S_DENIED,"background output denied");
      require(WaitJob(h,&result,1000)==S_OK && result.pid==pid && Close(h)==S_OK,"typed final result");
      require(TerminalGetInfo(t,&after)==S_OK && after.foreground==before.foreground && !after.mode,
              "restored before completion");
      if (streq(mode,"worker")) require(result.reason==PROCESS_EXITED && result.code==7,"worker code");
      output(&cli,"G2 restored\n");
      if (automatic) return 0;
      output(&cli, "G2 ready\n");
    }
  }
  int a = TerminalCreate(80, 25), b = TerminalCreate(80, 25);
  require(a > 0 && b > 0, "two controls");
  int dir = StartDirectory();
  require(dir > 0, "directory grant");
  int shell[2] = {startRoot(a,dir,"auto"),startRoot(b,dir,"auto")};
  require(shell[0]>0 && shell[1]>0,"two independent roots");
  require(startRoot(a,dir,"auto")==S_BUSY,"second root rejected");
  int control[2]={a,b};
  u32 begin;
  for (int i=0;i<2;++i) {
    ProcessCompletion done;
    require(ProcessWaitFor(shell[i], &done, 300) == 0 &&
                done.reason == PROCESS_EXITED && !done.code,
            "root completed");
    Close(shell[i]);
    Close(control[i]);
  }

  int t = TerminalCreate(80, 25);
  int root = startRoot(t,dir,"auto-fail");
  require(root > 0, "rollback root");
  SystemInfo system;
  u32 fillers[62];
  require(QuerySystemInfo(&system) == S_OK && system.max_processes == 64,
          "process quota baseline");
  // Untracked fillers isolate process exhaustion from the parent's handle quota.

  for (u32 i = 2; i < system.max_processes; ++i) {
    int pid = TestDetached("/boot/brokerqa.xqtb", "hold-process-slot");
    require(pid > 0, "fill process table"); fillers[i - 2] = pid;
  }
  require(TerminalFeed(t,TERM_TEXT,"X\n",2,0)==S_OK,"release after process exhaustion");
  ProcessCompletion result;
  require(ProcessWaitFor(root, &result, 300) == 0 && !result.code,
          "process quota checked in root");
  Close(root);
  for (u32 pid : fillers) { require(ManageProcess(pid) == S_OK, "cancel quota filler"); }
  begin = StreamTicks();
  for (u32 pid : fillers) {
    ProcessInfoV2 info{sizeof(ProcessInfoV2), 2};
    while (ProcessDetails(pid, &info) != S_NOTFOUND) { require(StreamTicks() - begin < 1000, "quota filler cleanup"); Yield(1); }
  }
  Close(t);
  t = TerminalCreate(80, 25);
  root = startRoot(t,dir,"auto-handles");
  require(root>0,"handle quota root");
  require(ProcessWaitFor(root, &result, 300) == 0 && !result.code,
          "handle failure delivered");
  Close(root);
  Close(t);
  t = TerminalCreate(80, 25);
  root = startRoot(t,dir,"auto-spin");
  require(root>0,"owned group root");
  TerminalInfo state{};
  begin=StreamTicks();
  while (true) {
    require(TerminalGetInfo(t,&state)==S_OK,"owned session");
    if (state.foreground && state.foreground!=rootPid) break;
    require(StreamTicks()-begin<300,"job enters foreground"); Yield(1);
  }
  u32 job=state.foreground;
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
  ProcessInfoV2 info{sizeof(ProcessInfoV2),2};
  begin=StreamTicks();
  while (ProcessDetails(job,&info)!=S_NOTFOUND) {
    require(StreamTicks()-begin<300,"last controller cancels child"); Yield(1);
  }
  Close(dir);
  Log("INTERACTIVE SUITE PASS\n");
  return 0;
}
