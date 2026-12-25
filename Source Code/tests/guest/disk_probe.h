#include "file_fixture.h"
#ifndef SINO_DISK_PROBE_H
#define SINO_DISK_PROBE_H
namespace diskprobe {
static void diskRequire(bool ok, u32 line) { if (!ok) { char text[16]; number(line,text); Log("USER PROBE FAIL: disk wait line="); Log(text); Log("\n"); Exit(1); } }
#define require(ok) diskRequire((ok),__LINE__)
static u8 bytes[8192];
static int stageHandle;
static void* output;
static int replacement;
static int closer(void*) {
  Yield(2);
  require(Close(stageHandle) == 0 && AnonUnmap(output) == 0);
  const int home = GrantDirectory("/home/user", FS_WORKSPACE_RIGHTS);
  replacement = TestFileStage(home, "replacement", 0);
  require(replacement > 0 && TestFileWriteAt(replacement, 0, "untouched", 9) == 9);
  require(Close(home) == 0);
  Log("DISK OUTPUT REMOVED\n"); return 0;
}
static int run(const char* mode) {
  if (streq(mode, "/disk-read")) {
    const int boot = GrantDirectory("/boot", FS_LOOKUP | FS_READ | FS_ENUM);
    const int file = OpenAt(boot, "probe.snx", FS_READ, 0);
    require(boot > 0 && file > 0 && TestFileReadAt(file, 0, bytes, 32) == 32);
#ifdef SINO_EXT2_CANDIDATE
    u8 entry[560];DirPageV2 page{sizeof(page),2};page.buffer=(u32)entry;page.capacity=sizeof(entry);
    require(DirectoryReadV2(boot,&page)==0&&page.count);
#else
    DirEntry entry[2]; DirPage page{}; page.buffer = (u32)entry; page.capacity = 2;
    require(DirectoryRead(boot, &page) == 0 && page.count);
#endif
    require(Close(file) == 0 && Close(boot) == 0);
    Log("DISK READ DONE\n"); return 0;
  }
  if (streq(mode, "/disk-speed")) {
    for (u32 i = 0; i < sizeof(bytes); ++i) { bytes[i] = (u8)i; }
    require(TestWrite("/home/user/disk-speed", bytes, sizeof(bytes)) == 0);
    require(TestSync() == 0); Log("DISK SPEED DONE\n"); return 0;
  }
  if (streq(mode, "/disk-verify")) {
    for (u32 which = 0; which < 2; ++which) {
      require(TestRead(which ? "/home/user/disk-b" : "/home/user/disk-a", bytes, sizeof(bytes)) == sizeof(bytes));
      for (u32 i = 0; i < sizeof(bytes); ++i) require(bytes[i] == (u8)(i * 7 + 2 + (which ? 23 : 11)));
    }
    Log("DISK COLD VERIFIED\n"); return 0;
  }
  if (streq(mode, "/disk-output")) {
    const int home = GrantDirectory("/home/user", FS_WORKSPACE_RIGHTS);
    stageHandle = TestFileStage(home, "disk-output", 0);
    require(home > 0 && stageHandle > 0 && TestFileWriteAt(stageHandle, 0, "pin", 3) == 3);
    TestCommitInfo published;
    require(TestFilePublish(stageHandle, &published) == 0);
    const u32 address = AnonMap(4096); require(AnonMapStatus(address) == 0);
    output = (void*)address; *(volatile u32*)output = 0;
    Log("DISK COMMIT READY\n");
#ifdef SINO_EXT2_CANDIDATE
    Yield(50); // Host arms the delay after stage I/O, specifically for Commit.
#endif
    const int tid = sino::thread::create(closer, nullptr); require(tid > 0);
    require(TestFileCommit(stageHandle, (TestCommitInfo*)output) == S_INVALID);
    ThreadResult result; require(sino::thread::join(tid, &result, 500) == 0);
    TestFileStat check{}; require(TestFileGetStat(replacement, &check) == 0);
    require(check.length == 9 && check.kind == FILE_STAGING);
    require(Close(replacement) == 0 && Close(home) == 0);
    Log("DISK OUTPUT REVALIDATED\n"); return 0;
  }
  const bool a = streq(mode, "/disk-a");
  const char* path = a ? "/home/user/disk-a" : "/home/user/disk-b";
  Log(a ? "DISK A START\n" : "DISK B START\n");
  for (u32 round = 0; round < 3; ++round) {
    for (u32 i = 0; i < sizeof(bytes); ++i) bytes[i] = (u8)(i * 7 + round + (a ? 11 : 23));
    require(TestWrite(path, bytes, sizeof(bytes)) == 0 && TestSync() == 0);
  }
  Log(a ? "DISK A DONE\n" : "DISK B DONE\n"); return 0;
}
}
#undef require
#endif
