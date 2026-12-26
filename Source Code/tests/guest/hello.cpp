#include "sdk.h"

static int exercise() {
  char path[64] = "!";
  if (GetCwd(path,1)!=S_LIMIT || path[0]!='!' || Chdir("missing/..")!=S_NOTFOUND ||
      Chdir("../..")!=S_DENIED || Chdir("/boot")!=S_DENIED ||
      GetCwd(path,sizeof(path)) || !streq(path,"/cwd-test")) return 11;
  int f=Open("a.txt",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  if (f<=0 || FileWriteAtV2(f,0,"A",1)!=1 || Close(f)) return 12;
  int dir=Open("src",FS_LOOKUP,OPEN_CREATE|OPEN_DIRECTORY|OPEN_EXCLUSIVE);
  if (dir<=0 || Close(dir)) return 13;
  int tid = sino::thread::create([](void*) { return Chdir("src"); });
  ThreadResult joined{};
  if (tid<=0 || sino::thread::join(tid,&joined,500) || joined.code ||
      GetCwd(path,sizeof(path)) || !streq(path,"/cwd-test/src")) return 20;
  if (Rename("/cwd-test","/moved")!=S_BUSY || Remove("../src",true)!=S_BUSY) return 14;
  f=Open("/boot/hello.snx",FS_READ);
  if (f<=0 || Close(f)) return 15;
  ProcessCreateSpec spec{};
  spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
  spec.image_directory=StartBootDirectory(); spec.path=(u32)"hello.snx";
  u32 pid=0;
  int child=CreateChild(&spec,&pid);
  ProcessCompletion result{};
  if (child<=0 || WaitProcess(child,&result,500) || result.code!=44 || Close(child)) return 16;
  if (GetCwd(path,sizeof(path)) || !streq(path,"/cwd-test/src") || Chdir("..")) return 17;
  if (Remove("src",true) || Rename("a.txt","b.txt") || Remove("/home/user/cwd-test/b.txt")) return 18;
  CommitInfoV2 saved{};
  return CommitWorkspace(&saved) ? 19 : 0;
}

// No ambient directory authority comes with the executable itself.
int main(void) {
  if (StartDirectory() > 0) {
    static CliInfo info;
    char cwd[64];
    if (GetCwd(cwd,sizeof(cwd)) || QueryCliInfo(&info)) return 5;
    if (info.argc==1 && streq(info.bytes,"persist")) {
      ProcessCreateSpec spawn{};
      const char mode[] = "after-parent";
      u32 offset=0,pid=0;
      spawn.size=sizeof(spawn); spawn.version=1; spawn.policy=PROCESS_STRICT;
      spawn.image_directory=StartBootDirectory(); spawn.path=(u32)"hello.snx";
      spawn.argc=1; spawn.argv_bytes=sizeof(mode); spawn.argv=(u32)mode; spawn.offsets=(u32)&offset;
      spawn.out=info.out;
      int child=CreateChild(&spawn,&pid);
      if (child<=0 || Chdir("/") || Close(child)) return 21;
      return 0;
    }
    if (info.argc==1 && streq(info.bytes,"after-parent")) {
      Yield(10);
      if (GetCwd(cwd,sizeof(cwd)) || !streq(cwd,"/lab")) return 22;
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
      if (!streq(cwd,"/cwd-test/src") || Chdir("..")) return 6;
      int f = Open("a.txt",FS_READ);
      char byte;
      if (f<=0 || FileReadAtV2(f,0,&byte,1)!=1 || byte!='A' || Close(f)) return 7;
      return 44;
    }
    if (info.argc!=2 || !streq(info.bytes,"one") || !streq(info.bytes+info.offsets[1],"two")) return 8;
    if (streq(cwd,"/cwd-test")) {
      if (int error = exercise()) return error;
    } else if (!streq(cwd,"/")) return 9;
    return StreamWrite(info.out,"hello one two\n",14)==14 ? 42 : 10;
  }
  if (StartDirectory() != S_NOTFOUND) return 1;
  int boot = StartBootDirectory();
  if (boot == S_NOTFOUND) {
    static CliInfo cli;
    if (QueryCliInfo(&cli) == S_OK && cli.argc) {
      if (cli.argc != 2 || !streq(cli.bytes, "one") || !streq(cli.bytes + cli.offsets[1], "two") ||
          StreamWrite(cli.out, "hello one two\n", 14) != 14) return 4;
    }
    return 42;
  }
  if (boot <= 0 || api(SYS_DUP, boot, FS_EXECUTE, 0) != S_BADHANDLE ||
      api(SYS_DUP, boot, FS_DELEGATE, 0) != S_BADHANDLE) return 2;
  int reader = api(SYS_DUP, boot, FS_LOOKUP | FS_READ, 0);
  if (reader <= 0 || Close(reader) != S_OK) return 3;
  return 43;
}
