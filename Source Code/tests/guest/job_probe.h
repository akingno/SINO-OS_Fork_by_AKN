#include "file_fixture.h"
#ifndef SINO_JOB_PROBE_H
#define SINO_JOB_PROBE_H
#include "process_create.h"
#include "../../user/interactive.h"
namespace jobprobe {
static CliInfo cli;
static u32 ticks() { return StreamTicks(); }
static void require(bool ok, const char* why) { if (!ok) { Log("USER PROBE FAIL: job "); Log(why); Log("\n"); Exit(1); } }
static u32 pidOf(int handle) { for (const auto& c : test_children) { if (c.handle == handle) { return c.pid; } } return 0; }
static ProcessCompletion done(int h) { ProcessCompletion r{}; require(WaitProcess(h,&r,2000)==S_OK && Close(h)==S_OK,"completion cleanup"); return r; }
static int start(int control, const char* mode, u32 id, int directory) {
  ProcessCreateSpec s{}; u32 pid=0, offset=0;
  s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT;
  s.image_directory=StartBootDirectory(); s.path=(u32)"probe.snx";
  s.boot_directory=s.image_directory; s.boot_rights=FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE;
  s.control=control; s.request_id=id; s.directory=directory; s.directory_rights=directory?FS_WORKSPACE_RIGHTS:0;
  if(!id) { s.argc=1; s.argv_bytes=strlen(mode)+1; s.argv=(u32)mode; s.offsets=(u32)&offset; }
  int h=CreateProcess(&s,&pid); require(h>0,"bound creation"); return TestRemember(h,pid);
}
static int child(const char* mode, int directory=0) {
  u32 offset=0; int h=TestCreate("/boot/probe.snx",1,strlen(mode)+1,mode,&offset,
    directory,directory?FS_WORKSPACE_RIGHTS:0,cli.in,cli.out,cli.err);
  require(h>0,"explicit terminal stream delegation"); return h;
}
static void checkpoint(char value) { require(StreamWrite(cli.out,&value,1)==1,"checkpoint output"); }
static void readByte() { char c; require(StreamReadBlocking(cli.in,&c,1,1000)==1 && c=='X',"group input wake"); }
static int run(const char* mode) {
  StartInfo info{}; require(QueryStartInfo(&info)==S_OK,"policy");
  if(info.policy==PROCESS_STRICT) {
    require(QueryCliInfo(&cli)==S_OK,"structured arguments");
    int t=TerminalCurrent();
    if(streq(mode,"/j17-read")) { require(t==S_NOTFOUND,"stream delegation does not grant primary control"); checkpoint('W'); readByte(); return 0; }
    if(streq(mode,"/j17-save")) {
      checkpoint('W'); TestCommitInfo result{}; TestDirectoryCommit(StartDirectory(),&result);
      require(false,"canceled storage member returned to user"); return 1;
    }
    if(mode[5]=='r' && mode[6]==':') {
      static InteractiveSpec request{};
      request.size=sizeof(request); request.version=1; request.program=IX_COMMAND; request.id=1;
      copy(request.argv,"/j17-l:"); copy(request.argv+7,mode+7); request.argc=1; request.bytes=strlen(request.argv)+1;
      request.rights=StartDirectory()>0?FS_WORKSPACE_RIGHTS:0;
      require(TerminalMode(t,TERM_LINE|TERM_ECHO|TERM_PROCESSED)==S_OK && InteractiveSubmit(t,&request)==S_OK,"submit job");
      InteractiveResult result{}; require(InteractiveResultWait(t,1,&result)==S_OK && result.status==S_OK,"job result");
      bool cancel=streq(mode+7,"cancel")||streq(mode+7,"storage");
      require(result.completion.reason==(cancel?PROCESS_CANCELED:PROCESS_EXITED) && result.completion.code==(cancel?0:17),"leader result retained");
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
      require(TerminalMode(t,TERM_ECHO)==S_OK,"leader leaves raw mode");
      child("/j17-read"); return 17;
    }
    if(streq(kind,"storage")) {
      child("/j17-save",StartDirectory()); checkpoint('D');
      TestCommitInfo result{}; TestDirectoryCommit(StartDirectory(),&result);
      require(false,"canceled lock owner returned to user"); return 1;
    }
    int one=child("/j17-read"),two=child("/j17-read");
    if(streq(kind,"cancel")) { checkpoint('C'); for(;;) Yield(1); }
    require(done(one).reason==PROCESS_EXITED && done(two).reason==PROCESS_EXITED,"all group readers progress"); return 17;
  }
  const char* kind=mode+5; // /j17-<case>
  const bool storage=streq(kind,"storage");
  int directory=storage?GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS):0;
  require(!storage||directory>0,"storage grant");
#ifdef SINO_EXT2_CANDIDATE
  if(storage){Log("JOB STORAGE READY\n");Yield(50);}
#endif
  int control=TerminalCreate(80,25); require(control>0,"session control");
  char rootMode[40]; copy(rootMode,"/j17-r:"); copy(rootMode+7,kind);
  int root=start(control,rootMode,0,directory);
  InteractiveRequestInfo request{}; u32 begin=ticks();
  while(InteractiveRequest(control,&request)==S_AGAIN) { require(ticks()-begin<500,"request timeout"); Yield(1); }
  int leader=start(control,nullptr,request.id,directory); u32 leaderPid=pidOf(leader);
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
    ProcessCompletion early{}; require(WaitProcess(leader,&early,100)==S_OK && early.code==17,"leader exits first");
    require(InteractiveFinish(control,leader)==S_AGAIN,"unfinished descendant retains foreground");
    TerminalInfo term{}; require(TerminalGetInfo(control,&term)==S_OK && term.foreground==leaderPid && term.mode==(TERM_ECHO|TERM_PROCESSED),"leader exit restores only processed bit");
  }
  if(storage) {
    Yield(5); Log("JOB STORAGE CANCEL\n");
    require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"cancel sleeping job");
    ProcessCompletion pending{};
    // Either member can own the sleeping device operation. The whole job must wait.
    require(InteractiveFinish(control,leader)==S_AGAIN,"no job publication before device unwind");
  } else if(streq(kind,"raw")||streq(kind,"cancel")||streq(kind,"linger")) {
    require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"Ctrl+C routed by terminal mode");
  } else { require(TerminalFeed(control,TERM_TEXT,"XX",streq(kind,"linger")?1:2,0)==S_OK,"feed all foreground readers"); }
  begin=ticks(); int status;
  while((status=InteractiveFinish(control,leader))==S_AGAIN) { require(ticks()-begin<1500,"job cleanup bounded"); Yield(1); }
  require(status==S_OK,"finish complete job");
  require(Close(leader)==S_OK,"leader observer close");
  auto result=done(root); require(result.reason==PROCESS_EXITED && !result.code,"root resumed with correct state");
  require(Close(control)==S_OK && (!directory || Close(directory)==S_OK),"session cleanup");
  Log("JOB PASS "); Log(kind); Log("\n"); return 0;
}
}
#endif
