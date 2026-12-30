// Private ordinary-image substitution for conhost and pvsh. No ShellBridge.
#include "sdk.h"

static void require(bool ok, const char* why) {
  if (!ok) { Log(why); Log("USER PROBE FAIL root\n"); Exit(1); }
}

static bool at(const char* path) {
  char cwd[128];
  return !GetCwd(cwd,sizeof(cwd)) && streq(cwd,path);
}

static void readable(const char* path) {
  int f = Open(path,FS_READ);
  char byte;
  require(f>0 && FileReadAtV2(f,0,&byte,1)==1 && !Close(f),path);
}

static int launch(const char* path,int directory=0,int control=0) {
  ProcessCreateSpec s{};
  s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT;
  s.image_directory=control ? (u32)directory : FS_AT_CWD;
  s.path=(u32)path; s.control=control;
  s.directory=directory; s.directory_rights=directory ? FS_RIGHTS : 0;
  u32 pid=0;
  return CreateProcess(&s,&pid);
}

static void completed(int h,int code) {
  ProcessCompletion result{};
  require(h>0,"create child");
  require(!WaitProcess(h,&result,1500) && result.reason==PROCESS_EXITED &&
          result.code==code && !Close(h),"child result");
}

int main() {
  if (int root=WorkspaceDirectory(); root>0) {
    ConsoleView view{};
    require(!api(SYS_CONSOLE,(u32)ConsoleOp::View,(u32)&view,sizeof(view)) && view.columns==80 && view.rows==25,"VGA view");
    auto bind=[&]() { return api(SYS_CONSOLE,(u32)ConsoleOp::Bind,(u32)&view,sizeof(view)); };
    int control=bind();
    view.control=control; view.layout=1; ++view.binding;
    static TerminalCell pair[2]={{0x4f60,7,0,0},{0,7,0,TERMINAL_CELL_CONTINUATION}};
    ConsoleRegion r{sizeof(r),ConsoleVersion,(u32)control,view.binding,1,0,0,2,1,2,(u32)pair,sizeof(pair),1,0};
    auto submit=[&]() { return api(SYS_CONSOLE,(u32)ConsoleOp::Region,(u32)&r,sizeof(r)); };
    require(control>0 && !submit() && bind()==control && submit()==S_CHANGED,"rebind invalidates frame");
    ++r.binding;
    r.layout=2; require(submit()==S_CHANGED,"stale layout"); r.layout=1;
    r.address=USER_BASE; require(submit()==S_INVALID,"unmapped source"); r.address=(u32)pair;
    pair[1].attributes=2; require(submit()==S_INVALID,"bad continuation"); pair[1].attributes=1;
    r.width=1; r.bytes=8; require(submit()==S_INVALID,"cut source glyph");
    pair[0].codepoint='A'; require(submit()==S_INVALID,"cut destination glyph");
    r.width=2; r.bytes=16; pair[1]={'B',7,0,0};
    r.cursor=2000; require(submit()==S_INVALID,"invalid cursor"); r.cursor=ConsoleHidden;
    require(!submit() && api(SYS_CONSOLE,1,0,4004)==S_INVALID,"recover and reject retired frame");
    require(root>0 && control>0,"namespace grant");
    completed(launch("boot/pvsh.xqtb",root,control),42);
    Log("ROOT done\n");
    for (;;) Yield(100);
  }
  require(api(SYS_START_DIRECTORY,1,0,0)==S_INVALID && StartDirectory()>0,"only one directory");
  if (at("/apps")) {
    require(!Chdir("../home/user") && at("/home/user"),"inherited root");
    readable("published");
    return 39;
  }
  require(at("/"),"directory grant starts at its root");
  if (TerminalCurrent()==S_NOTFOUND) {
    readable("/local");
    require(Chdir("..")==S_DENIED && Chdir("/..")==S_DENIED,"confined parent");
    require(Open("/boot/pvsh.xqtb",FS_READ)==S_NOTFOUND &&
            Open("../program.xqtb",FS_READ)==S_DENIED,"confined open");
    require(launch("/boot/pvsh.xqtb")==S_NOTFOUND && launch("../../boot/pvsh.xqtb")==S_DENIED,
            "confined image");
    require(WorkspaceDirectory()==S_DENIED,"no ambient grant");
    return 37;
  }

  require(!Chdir("/home/user") && at("/home/user"),"Shell chooses home");
  require(launch("program.xqtb")==S_DENIED && launch("/home/user/program.xqtb")==S_DENIED,
          "data execution");
  require(!Rename("program.xqtb","renamed"),"rename data");
  require(launch("box/../renamed")==S_DENIED && launch("/home/user/renamed")==S_DENIED,
          "renamed data execution");
  int box=Open("box",FS_RIGHTS,OPEN_DIRECTORY);
  require(box>0,"box grant");
  completed(launch("../../boot/pvsh.xqtb",box),37);
  require(!Close(box),"close box");
  Log("ROOT noexec\n");
  Log("ROOT confined\n");

  int f=Open("/boot/pvsh.xqtb",FS_WRITE);
  require(f>0 && FileWriteAtV2(f,0,"x",1)==S_READONLY && !Close(f),"write system");
  require(Open("/apps/new",FS_WRITE,OPEN_CREATE)==S_READONLY &&
          Open("/boot/pvsh.xqtb",FS_WRITE,OPEN_TRUNCATE)==S_READONLY,"create or truncate system");
  require(Remove("/boot/pvsh.xqtb")==S_READONLY &&
          Rename("/boot/pvsh.xqtb","/apps/moved")==S_READONLY,"remove or rename system");
  require(FileStageV2(FS_AT_CWD,"/apps/new",0,0,FILE_STAGE_EXPECT_ABSENT)==S_READONLY,
          "stage system");
  Log("ROOT readonly\n");
  int stage=FileStageV2(FS_AT_CWD,"published",0,0,FILE_STAGE_EXPECT_ABSENT);
  CommitInfoV2 result{};
  require(stage>0 && FileWriteAtV2(stage,0,"x",1)==1 && !FilePublishV2(stage,&result) &&
          result.published && !Close(stage),"publish data");
  int dir=Open(".",FS_COMMIT,OPEN_DIRECTORY);
  require(dir>0 && !DirectoryCommitV2(dir,&result) && result.durable && !Close(dir),"commit data");

  readable("/home/user/../../boot/pvsh.xqtb");
  require(!Chdir("../../boot") && at("/boot"),"cross mount relative");
  readable("../home/user/box/local");
  require(!Chdir("/apps") && at("/apps"),"absolute cwd");
  ProcessCreateSpec child{};
  child.size=sizeof(child); child.version=1; child.policy=PROCESS_STRICT;
  child.image_directory=FS_AT_CWD; child.path=(u32)"/boot/pvsh.xqtb";
  u32 pid=0;
  completed(CreateChild(&child,&pid),39);
  require(at("/apps") && !Chdir("/") && at("/"),"independent cwd");
  require(!Chdir("/home/user") && at("/home/user"),"home again");
  Log("ROOT crossing\n");
  return 42;
}
