#include "sdk.h"

static int exercise() {
  char path[64] = "!";
  if (GetCwd(path,1)!=S_LIMIT || path[0]!='!' || Chdir("missing/..")!=S_NOTFOUND ||
      Chdir("../../../..")!=S_DENIED || Chdir("/boot") || Chdir("/home/user/cwd-test") ||
      GetCwd(path,sizeof(path)) || !streq(path,"/home/user/cwd-test")) return 11;
  int f=Open("a.txt",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  if (f<=0 || FileWriteAtV2(f,0,"A",1)!=1 || Close(f)) return 12;
  int dir=Open("src",FS_LOOKUP,OPEN_CREATE|OPEN_DIRECTORY|OPEN_EXCLUSIVE);
  if (dir<=0 || Close(dir)) return 13;
  int tid = pavonis::thread::create([](void*) { return Chdir("src"); });
  ThreadResult joined{};
  if (tid<=0 || pavonis::thread::join(tid,&joined,500) || joined.code ||
      GetCwd(path,sizeof(path)) || !streq(path,"/home/user/cwd-test/src")) return 20;
  if (Rename("/home/user/cwd-test","/home/user/moved")!=S_BUSY || Remove("../src",true)!=S_BUSY) return 14;
  f=Open("/boot/hello-fixture.xqtb",FS_READ);
  if (f<=0 || Close(f)) return 15;
  ProcessCreateSpec spec{};
  spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
  spec.image_directory=StartDirectory(); spec.path=(u32)"boot/hello-fixture.xqtb";
  u32 pid=0;
  int child=CreateChild(&spec,&pid);
  ProcessCompletion result{};
  if (child<=0 || WaitProcess(child,&result,500) || result.code!=44 || Close(child)) return 16;
  if (GetCwd(path,sizeof(path)) || !streq(path,"/home/user/cwd-test/src") || Chdir("..")) return 17;
  if (Remove("src",true) || Rename("a.txt","b.txt") || Remove("/home/user/cwd-test/b.txt")) return 18;
  CommitInfoV2 saved{};
  return CommitWorkspace(&saved) ? 19 : 0;
}

// No ambient directory authority comes with the executable itself.
int main(int argc,char** argv,char** envp) {
  if (StartupVector()) {
    if (!argv || !envp || argv[argc] || envp[StartupVector()->envc]) return 31;
    if (argc==1100 && streq(argv[0],"wide")) {
      static CliInfo old;
      if (QueryCliInfo(&old)!=S_LIMIT || *argv[1099] || !getenv("LONG") ||
          strlen(getenv("LONG"))!=5000 || !getenv("A") || !streq(getenv("A"),"parent")) return 32;
      if (setenv("A","child",1)) return 33;
      ProcessCreateSpec s{};
      s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT;
      s.image_directory=StartDirectory(); s.path=(u32)"boot/hello-fixture.xqtb";
      const char* args[]={"grandchild"};
      u32 pid=0;
      int h=CreateProcessVector(&s,&pid,1,args);
      ProcessCompletion result{};
      return h>0 && !WaitProcess(h,&result,1000) && !Close(h) && result.code==47 ? 46 : 34;
    }
    if (argc==1 && streq(argv[0],"grandchild"))
      return getenv("A") && streq(getenv("A"),"child") ? 47 : 35;
    if (argc==1 && streq(argv[0],"replacement"))
      return StartupVector()->envc==1 && getenv("A") && streq(getenv("A"),"=x") ? 48 : 36;
    if (!argc && *envp) return 37;
  }
  auto* startup = (const StartupInfo*)(USER_ARGUMENTS+STARTUP_INFO_OFFSET);
  if (startup->bytes==STARTUP_MAX && startup->argc==1 && startup->envc==1) {
    auto** a=(char**)startup->argv;
    auto** e=(char**)startup->envp;
    if (a[1] || e[1] || !streq(a[0],"/oom-startup") || e[0][0]!='X' ||
        strlen(e[0])+strlen(a[0])+18!=STARTUP_MAX) return 30;
    e[0][4096]='!';
    return 45;
  }
  char initial[64];
  if (StartDirectory() > 0 && !GetCwd(initial,sizeof(initial)) && !streq(initial,"/")) {
    if (argc==3 && streq(argv[0],"hello-fixture.xqtb") && streq(argv[1],"check-env") &&
        streq(argv[2],"a | b=x") && getenv("MSG") && streq(getenv("MSG"),argv[2]) &&
        !setenv("MSG","child",1)) {
      return StreamWrite(StartupVector()->out,"env received\n",13)==13 ? 42 : 39;
    }
    static CliInfo info;
    char cwd[64];
    if (GetCwd(cwd,sizeof(cwd)) || QueryCliInfo(&info)) return 5;
    if (StartupVector() && argc>0) {
      if (!streq(argv[0],"app.xqtb") && !streq(argv[0],"/boot/hello-fixture.xqtb") && !streq(argv[0],"hello-fixture.xqtb")) return 38;
      --argc; ++argv;
    }
    if (argc==1 && streq(argv[0],"persist")) {
      ProcessCreateSpec spawn{};
      const char mode[] = "after-parent";
      u32 offset=0,pid=0;
      spawn.size=sizeof(spawn); spawn.version=1; spawn.policy=PROCESS_STRICT;
      spawn.image_directory=StartDirectory(); spawn.path=(u32)"boot/hello-fixture.xqtb";
      spawn.argc=1; spawn.argv_bytes=sizeof(mode); spawn.argv=(u32)mode; spawn.offsets=(u32)&offset;
      spawn.out=info.out;
      int child=CreateChild(&spawn,&pid);
      if (child<=0 || Chdir("/") || Close(child)) return 21;
      return 0;
    }
    if (info.argc==1 && streq(info.bytes,"after-parent")) {
      Yield(10);
      if (GetCwd(cwd,sizeof(cwd)) || !streq(cwd,"/home/user/lab")) return 22;
      int source=Open("input",FS_READ);
      char data[6];
      if (source<=0 || FileReadAtV2(source,0,data,sizeof(data))!=6 || Close(source)) return 23;
      int file=Open("../cwd-saved",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
      CommitInfoV2 commit{};
      if (file<=0 || FileWriteAtV2(file,0,data,sizeof(data))!=6 || Close(file) ||
          CommitWorkspace(&commit) || !commit.durable) return 24;
      return StreamWrite(info.out,"cwd saved\n",10)==10 ? 0 : 25;
    }
    if (!info.argc) {
      if (!streq(cwd,"/home/user/cwd-test/src") || Chdir("..")) return 6;
      int f = Open("a.txt",FS_READ);
      char byte;
      if (f<=0 || FileReadAtV2(f,0,&byte,1)!=1 || byte!='A' || Close(f)) return 7;
      return 44;
    }
    if (StartupVector() && (!getenv("HOME") || !streq(getenv("HOME"),"/home/user") ||
        !getenv("PWD") || !streq(getenv("PWD"),cwd) || !StartupVector()->in ||
        !StartupVector()->out || !StartupVector()->err)) return 40;
    if (argc!=2 || !streq(argv[0],"one") || !streq(argv[1],"two")) return 8;
    if (streq(cwd,"/home/user/cwd-test")) {
      if (int error = exercise()) return error;
    } else if (!streq(cwd,"/home/user")) return 9;
    return StreamWrite(info.out,"hello one two\n",14)==14 ? 42 : 10;
  }
  int grant = StartDirectory();
  if (grant == S_NOTFOUND) {
    static CliInfo cli;
    if (QueryCliInfo(&cli) == S_OK && cli.argc) {
      if (cli.argc != 2 || !streq(cli.bytes, "one") || !streq(cli.bytes + cli.offsets[1], "two") ||
          StreamWrite(cli.out, "hello one two\n", 14) != 14) return 4;
    }
    return 42;
  }
  if (grant <= 0 || api(SYS_DUP, grant, FS_EXECUTE, 0) != S_BADHANDLE ||
      api(SYS_DUP, grant, FS_DELEGATE, 0) != S_BADHANDLE) return 2;
  int reader = api(SYS_DUP, grant, FS_LOOKUP | FS_READ, 0);
  if (reader <= 0 || Close(reader) != S_OK) return 3;
  return 43;
}
