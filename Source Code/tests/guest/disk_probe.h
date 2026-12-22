#ifndef SINO_DISK_PROBE_H
#define SINO_DISK_PROBE_H
namespace diskprobe {
static void require(bool ok) { if (!ok) { Log("USER PROBE FAIL: disk wait\n"); Exit(1); } }
static u8 bytes[8192];
static int stageHandle;
static void* output;
static int closer(void*) {
  Yield(2);
  require(Close(stageHandle) == 0 && AnonUnmap(output) == 0);
  Log("DISK OUTPUT REMOVED\n"); return 0;
}
static int run(const char* mode) {
  if (streq(mode, "/disk-verify")) {
    for (u32 which = 0; which < 2; ++which) {
      require(Read(which ? "/home/user/disk-b" : "/home/user/disk-a", bytes, sizeof(bytes)) == sizeof(bytes));
      for (u32 i = 0; i < sizeof(bytes); ++i) require(bytes[i] == (u8)(i * 7 + 2 + (which ? 23 : 11)));
    }
    Log("DISK COLD VERIFIED\n"); return 0;
  }
  if (streq(mode, "/disk-output")) {
    const int home = GrantDirectory("/home/user", FS_RIGHTS);
    stageHandle = FileStage(home, "disk-output", 0);
    require(home > 0 && stageHandle > 0 && FileWriteAt(stageHandle, 0, "pin", 3) == 3);
    CommitInfo published;
    require(FilePublish(stageHandle, &published) == 0);
    const u32 address = AnonMap(4096); require(AnonMapStatus(address) == 0);
    output = (void*)address; *(volatile u32*)output = 0;
    const int tid = sino::thread::create(closer, nullptr); require(tid > 0);
    Log("DISK COMMIT READY\n");
    require(FileCommit(stageHandle, (CommitInfo*)output) == S_INVALID);
    ThreadResult result; require(sino::thread::join(tid, &result, 500) == 0);
    require(Close(home) == 0);
    Log("DISK OUTPUT REVALIDATED\n"); return 0;
  }
  const bool a = streq(mode, "/disk-a");
  const char* path = a ? "/home/user/disk-a" : "/home/user/disk-b";
  Log(a ? "DISK A START\n" : "DISK B START\n");
  for (u32 round = 0; round < 3; ++round) {
    for (u32 i = 0; i < sizeof(bytes); ++i) bytes[i] = (u8)(i * 7 + round + (a ? 11 : 23));
    require(Write(path, bytes, sizeof(bytes)) == 0 && Sync() == 0);
  }
  Log(a ? "DISK A DONE\n" : "DISK B DONE\n"); return 0;
}
}
#endif
