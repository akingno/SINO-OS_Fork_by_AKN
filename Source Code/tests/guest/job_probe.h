#include "file_fixture.h"
#ifndef PAVONIS_JOB_PROBE_H
#define PAVONIS_JOB_PROBE_H
#include "process_create.h"
namespace jobprobe {
static CliInfo cli;
static u32 ticks() { return StreamTicks(); }
static void require(bool ok, const char* why) { if (!ok) { Log("USER PROBE FAIL: job "); Log(why); Log("\n"); Exit(1); } }
static u32 pidOf(int handle) { for (const auto& c : test_children) { if (c.handle == handle) { return c.pid; } } return 0; }
static ProcessCompletion done(int h) { ProcessCompletion r{}; require(WaitProcess(h,&r,2000)==S_OK && Close(h)==S_OK,"completion cleanup"); return r; }
static int start(int control, const char* mode, bool job, int directory, bool allowLimit=false) {
  ProcessCreateSpec s{}; u32 pid=0, offset=0;
  s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT;
  s.image_directory=StartDirectory(); s.path=(u32)"boot/probe.xqtb";
  s.control=control; s.directory=StartDirectory();
  s.directory_rights=directory ? FS_RIGHTS : FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE;
  if(job) { s.job=PROCESS_NEW_JOB; s.in=cli.in; s.out=cli.out; s.err=cli.err; }
  s.argc=1; s.argv_bytes=strlen(mode)+1; s.argv=(u32)mode; s.offsets=(u32)&offset;
  int h=CreateProcess(&s,&pid);
  if (allowLimit && h==S_LIMIT) { require(!pid,"no failed identity"); return h; }
  require(h>0,"bound creation"); return TestRemember(h,pid);
}
static int child(const char* mode, int directory=0) {
  u32 offset=0; int h=TestCreate("/boot/probe.xqtb",1,strlen(mode)+1,mode,&offset,
    directory,directory?FS_RIGHTS:0,cli.in,cli.out,cli.err);
  require(h>0,"explicit terminal stream delegation"); return h;
}
static void checkpoint(char value) { require(StreamWrite(cli.out,&value,1)==1,"checkpoint output"); }
static void readByte() { char c; require(StreamReadBlocking(cli.in,&c,1,1000)==1 && c=='X',"group input wake"); }
static void directJob(int terminal, bool cancel=false) {
  PipePair pipe{};
  require(PipeCreate(64, &pipe) == S_OK, "direct stdin");
  ProcessCreateSpec s{};
  u32 offset = 0, pid = 0;
  const char mode[] = "/j17-direct";
  s.size = sizeof(s); s.version = 1; s.policy = PROCESS_STRICT; s.job = PROCESS_NEW_JOB;
  s.image_directory = s.directory = StartDirectory();
  s.directory_rights = FS_LOOKUP | FS_EXECUTE | FS_DELEGATE | FS_READ | FS_ENUM;
  s.path = (u32)"boot/probe.xqtb"; s.argc = 1; s.argv = (u32)mode;
  s.argv_bytes = sizeof(mode); s.offsets = (u32)&offset;
  s.in = pipe.read; s.out = cli.out; s.err = cli.err;
  int h = CreateProcess(&s, &pid);
  require(h > 0 && Close(pipe.read) == S_OK, "mixed job");
  require(ContinueJob(pid, 2) == S_INVALID && ContinueJob(pid, PROCESS_FOREGROUND) == S_OK,
          "explicit foreground start");
  ProcessCompletion r{};
  require(WaitProcess(h, &r, 500) == S_OK && r.code == 23, "direct leader exits first");
  TerminalInfo info{};
  require(TerminalGetInfo(terminal, &info) == S_OK && info.foreground == pid, "direct group retained");
  r.code = 99;
  require(WaitJob(h, &r, 2) == S_TIMEOUT && r.code == 99, "job still pending");
  if (cancel) require(!CancelJob(pid), "cancel descendant after leader exit");
  else require(StreamWrite(pipe.write, "X", 1) == 1, "release descendant");
  require(WaitJob(h, &r, 500) == S_OK && r.code == 23 && r.pid == pid && !r.detail, "group completion");
  require(!Close(pipe.write) && CancelJob(pid)==S_CLOSED, "stale job rejected");
  require(WaitJob(h, &r, 1) == S_OK && Close(h) == S_OK, "repeat job result");
  require(TerminalGetInfo(terminal, &info) == S_OK && info.foreground != pid && !info.mode, "direct job restores Shell");
}
static void detachedJob(int t) {
  PipePair pipe{};
  require(!PipeCreate(8,&pipe) && !TerminalMode(t,0), "raw shell before handoff");
  ProcessCreateSpec s{};
  u32 pid=0, offset=0;
  s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT; s.job=PROCESS_NEW_JOB;
  s.image_directory=StartDirectory(); s.path=(u32)"boot/probe.xqtb";
  s.argc=1; s.offsets=(u32)&offset;
  s.in=cli.in; s.out=pipe.write; s.err=cli.err;
  s.argv=(u32)"/j17-mix"; s.argv_bytes=sizeof("/j17-mix");
  int mixed=CreateProcess(&s,&pid);
  ProcessCompletion mixedResult{};
  char marker=0;
  require(mixed>0 && !ContinueJob(pid,PROCESS_FOREGROUND) && !WaitJob(mixed,&mixedResult,500) &&
          mixedResult.reason==PROCESS_EXITED && !mixedResult.code && !Close(mixed) &&
          StreamRead(pipe.read,&marker,1)==1 && marker=='M',"terminal input and stderr with pipe stdout");
  s.argv=(u32)"/j17-park"; s.argv_bytes=sizeof("/j17-park");
  s.in=pipe.read; s.out=s.err=pipe.write;
  int h=CreateProcess(&s,&pid);
  TerminalInfo info{};
  require(h>0 && !Close(pipe.read) && !Close(pipe.write) && !TerminalGetInfo(t,&info) &&
          CancelJob(info.foreground)==S_DENIED && CancelJob(0)==S_INVALID &&
          api(SYS_PROCESS_MANAGE,pid,(u32)ProcessManageOp::CancelJob,1)==S_INVALID,"restricted group cancel");
  checkpoint('Q');
  require(!TerminalWaitInput(t,500) && ContinueJob(pid,PROCESS_FOREGROUND)==S_INTERRUPTED &&
          !TakeShellInterrupt() && !ContinueJob(pid,PROCESS_FOREGROUND),"interrupt consumed before release");
  ProcessCompletion r{};
  require(!WaitJob(h,&r,500) && r.reason==PROCESS_STOPPED && r.detail==STOP_CTRL_Z,"detached stop");
  require(!ContinueJob(pid,0) && !CancelJob(pid) && !WaitJob(h,&r,500) &&
          r.reason==PROCESS_CANCELED && !r.detail && !Close(h),"detached resume and cancel");
}
#include "job_events.h"
static int run(const char* mode) {
  StartInfo info{}; require(QueryStartInfo(&info)==S_OK,"policy");
  if(mode[5]=='z') return events(mode+6,info.policy==PROCESS_STRICT);
  if(info.policy==PROCESS_STRICT) {
    require(QueryCliInfo(&cli)==S_OK,"structured arguments");
    int t=TerminalCurrent();
    if(streq(mode,"/j17-hangup") || streq(mode,"/j17-oom")) {
      ProcessCreateSpec s{};
      s.size = sizeof(s); s.version = 1; s.policy = PROCESS_STRICT; s.job = PROCESS_NEW_JOB;
      s.image_directory = StartDirectory(); s.path = (u32)"boot/hello-fixture.xqtb";
      u32 pid = 0;
      int h = CreateProcess(&s, &pid);
      require(h > 0, "parked leader");
      if (streq(mode,"/j17-oom")) {
        Log("PARKED RECLAIM READY\n");
        ProcessCompletion r{};
        require(WaitJob(h, &r, 500) == S_OK && r.pid == pid && r.reason == PROCESS_KILLED &&
                r.detail == PROCESS_DETAIL_OOM, "parked OOM result");
        require(ContinueJob(pid, PROCESS_FOREGROUND) == S_CLOSED && Close(h) == S_OK,
                "reclaimed job cannot resume");
        return 0;
      }
      require(Close(h) == S_OK, "drop parked observer");
      checkpoint('H');
      for (;;) Yield(1);
    }
    if(streq(mode,"/j17-mix")) {
      char byte=0;
      require(StreamRead(cli.in,&byte,1)==S_AGAIN && StreamReady(cli.err)==STREAM_WRITABLE &&
              StreamWrite(cli.out,"M",1)==1,"mixed roles usable");
      return 0;
    }
    if(streq(mode,"/j17-park")) { for (;;) Yield(1); }
    if(streq(mode,"/j17-direct")) {
      TerminalInfo self{};
      require(!TerminalGetInfo(t,&self) && CancelJob(self.foreground)==S_DENIED,"non-Shell cannot cancel");
      require(t > 0 && TerminalMode(t, TERM_PROCESSED) == S_OK, "leader primary");
      int member = TestCreate("/boot/probe.xqtb", 1, sizeof("/j17-pipe"), "/j17-pipe",
                              cli.offsets, 0, 0, cli.in, cli.out, cli.err);
      require(member > 0, "mixed descendant");
      ProcessCompletion r{};
      require(WaitJob(member, &r, 1) == S_INVALID, "member is not a leader");
      return 23;
    }
    if(streq(mode,"/j17-pipe")) { require(t == S_NOTFOUND, "no primary"); readByte(); return 0; }
    if(streq(mode,"/j17-read")) { require(t==S_NOTFOUND,"stream delegation does not grant primary control"); checkpoint('W'); readByte(); return 0; }
    if(streq(mode,"/j17-save")) {
      checkpoint('W'); TestCommitInfo result{}; CommitWorkspace(&result);
      require(false,"canceled storage member returned to user"); return 1;
    }
    if(mode[5]=='r' && mode[6]==':') {
      if (streq(mode+7, "linger")) { directJob(t); directJob(t,true); }
      if (streq(mode+7, "multiwait")) detachedJob(t);
      char name[40]; copy(name,"/j17-l:"); copy(name+7,mode+7);
      require(TerminalMode(t,TERM_LINE|TERM_ECHO|TERM_PROCESSED)==S_OK,"prepare job");
      int h=start(0,name,1,streq(mode+7,"storage"));
      require(ContinueJob(pidOf(h),PROCESS_FOREGROUND)==S_OK,"start job");
      ProcessCompletion result{};
      if (streq(mode+7,"linger")) {
        require(WaitProcess(h,&result,500)==S_OK && result.code==17,"leader exits first");
      }
      require(WaitJob(h,&result,2000)==S_OK,"whole job result");
      bool cancel=streq(mode+7,"cancel")||streq(mode+7,"storage");
      bool input=cancel||streq(mode+7,"linger");
      ProcessCompletion ordinary{};
      require(result.detail==(input?JOB_INPUT_CANCELED:0u) && !GetProcessResult(h,&ordinary) &&
              !ordinary.detail && ordinary.reason==result.reason && ordinary.code==result.code &&
              !WaitJob(h,&ordinary,1) && ordinary.detail==result.detail && !Close(h),"job-only input flag");
      require(result.reason==(cancel?PROCESS_CANCELED:PROCESS_EXITED) && result.code==(cancel?0:17),"leader result retained");
      TerminalInfo terminal{}; require(TerminalGetInfo(t,&terminal)==S_OK && terminal.mode==0,"raw Shell mode restored atomically");
      return 0;
    }
    const char* kind=mode+7;
    if(streq(kind,"raw")) {
      require(TerminalMode(t,0)==S_OK,"raw input mode"); checkpoint('R');
      TerminalEvent event{}; u32 begin=ticks();
      while(TerminalNextEvent(t,&event)==S_AGAIN) { require(ticks()-begin<500,"raw key timeout"); Yield(1); }
      require(event.type==TERM_KEY && event.value==3,"Ctrl+C delivered as key"); return 17;
    }
    require(TerminalMode(t,TERM_PROCESSED)==S_OK,"processed raw bytes");
    if(streq(kind,"linger")) {
      TerminalInfo info{};
      require(!TerminalGetInfo(t,&info) && !TerminalCall(TERM_FOREGROUND_MODE,t,nullptr,0,
          TERM_PROCESSED|TERM_ORDERED|TERM_CAPTURE,info.input_epoch),"leader captures controls");
      child("/j17-read"); return 17;
    }
    if(streq(kind,"storage")) {
      child("/j17-save",StartDirectory()); checkpoint('D');
      TestCommitInfo result{}; CommitWorkspace(&result);
      require(false,"canceled lock owner returned to user"); return 1;
    }
    int one=child("/j17-read"),two=child("/j17-read");
    if(streq(kind,"cancel")) {
      __asm__ volatile("fldpi");
      checkpoint('C');
      for (;;) { __asm__ volatile("fchs"); Yield(1); }
    }
    require(done(one).reason==PROCESS_EXITED && done(two).reason==PROCESS_EXITED,"all group readers progress"); return 17;
  }
  const char* kind=mode+5; // /j17-<case>
  if (streq(kind,"parked")) {
    int owner = TerminalCreate(80,25);
    auto r = done(start(owner, "/j17-oom", 0, 0));
    require(r.reason == PROCESS_EXITED && !r.code && Close(owner) == S_OK, "Shell survived reclaim");
    Log("PARKED RECLAIM PASS\n");
    return 0;
  }
  if (streq(kind,"cancel") || streq(kind,"hangup")) {
    int owner = TerminalCreate(80,25);
    int shell = start(owner, "/j17-hangup", 0, 0);
    char ready = 0;
    u32 startTick = ticks();
    while (TerminalDrain(owner, &ready, 1) == S_AGAIN) {
      require(ticks() - startTick < 300, "parked before hangup"); Yield(1);
    }
    require(ready == 'H' && Close(owner) == S_OK && done(shell).reason == PROCESS_CANCELED,
            "hangup with unobserved parked leader");
    if (streq(kind,"hangup")) { Log("PAUSE hangup PASS\n"); return 0; }
  }
  const bool storage=streq(kind,"storage");
  int directory=storage?StartDirectory():0;
  require(!storage||directory>0,"storage grant");
  if(storage){Log("JOB STORAGE READY\n");}
  int control=TerminalCreate(80,25); require(control>0,"session control");
  char rootMode[40]; copy(rootMode,"/j17-r:"); copy(rootMode+7,kind);
  int root=start(control,rootMode,0,directory);
  if (streq(kind,"multiwait")) {
    char signal=0;
    u32 since=ticks();
    while (TerminalDrain(control,&signal,1)==S_AGAIN) { require(ticks()-since<500,"before handoff"); Yield(1); }
    require(signal=='Q' && !TerminalFeed(control,TERM_KEY,nullptr,0,3),"interrupt before handoff");
    TerminalInfo info{};
    do {
      Yield(1);
      require(ticks()-since<500 && !TerminalGetInfo(control,&info),"wait for detached foreground");
    } while (info.foreground==pidOf(root));
    require(!TerminalFeed(control,TERM_KEY,nullptr,0,26),"stop detached group");
  }
  u32 begin=ticks();
  u32 workers=0; bool marker=false; char bytes[8];
  begin=ticks();
  for(;;) {
    int n=TerminalDrain(control,bytes,sizeof(bytes));
    if(n>0) for(int i=0;i<n;++i) { if(bytes[i]=='W') ++workers; else marker=true; }
    if((streq(kind,"raw")&&marker)||(streq(kind,"linger")&&workers==1)||
       (streq(kind,"multiwait")&&workers==2)||(streq(kind,"cancel")&&workers==2&&marker)||
       (storage&&workers==1&&marker)) break;
    require(ticks()-begin<500,"workers ready"); Yield(1);
  }
  if(streq(kind,"linger")) {
    TerminalInfo term{};
    while (true) {
      require(TerminalGetInfo(control,&term)==S_OK && term.foreground && term.foreground!=pidOf(root),"unfinished descendant retains foreground");
      if (term.mode==(TERM_ORDERED|TERM_PROCESSED)) break;
      require(ticks()-begin<500,"leader exit restores processed bit"); Yield(1);
    }
  }
  if(storage) {
    Yield(5); Log("JOB STORAGE CANCEL\n");
    require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"cancel sleeping job");
    require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"repeat interrupt during storage unwind");
    ProcessCompletion pending{};
    // Either member can own the sleeping device operation. The whole job must wait.
    require(GetProcessResult(root,&pending)==S_AGAIN,"no job publication before device unwind");
  } else if(streq(kind,"raw")||streq(kind,"cancel")||streq(kind,"linger")) {
    require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"Ctrl+C routed by terminal mode");
  } else { require(TerminalFeed(control,TERM_TEXT,"XX",streq(kind,"linger")?1:2,0)==S_OK,"feed all foreground readers"); }
  auto result=done(root); require(result.reason==PROCESS_EXITED && !result.code,"root resumed with correct state");
  require(Close(control)==S_OK && (!directory || Close(directory)==S_OK),"session cleanup");
  Log("JOB PASS "); Log(kind); Log("\n"); return 0;
}
}
#endif
