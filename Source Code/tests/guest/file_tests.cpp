#include "file_fixture.h"
#include "../support/retired-file-wire.h"
#include "process_create.h"
/* File object, directory grant, anonymous memory and cold-boot byte checks. */
#include "sdk.h"
#include "handle_fixture.h"
#include "thread_probe.h"
static_assert(SYS_DIR_GRANT == 0x13b && SYS_FILE_COMMIT == 0x146, "file object wire IDs");
static_assert(sizeof(ProcessCreateSpec) == 92, "creation ABI");
static u8 bytes[8192], output[8192];
static int held[handle_fixture::SlotMask];
static u32 checks;
static void require(int ok, const char* why) {
  checks++;
  if (!ok) { Log("FILESYS SELFTEST FAIL: "); Log(why); Log("\n"); Exit(1); }
}
static u8* map_test_pages(u32 bytes) {
  const u32 base = AnonMap(bytes);
  require(AnonMapStatus(base) == S_OK, "reserve anonymous test pages");
  return (u8*)base;
}
static int same(const u8* a, const u8* b, u32 size) {
  for (u32 i = 0; i < size; i++) if (a[i] != b[i]) return 0;
  return 1;
}
static int entries(int dir) {
  u8 buffer[560];DirPageV2 page{sizeof(page),2};page.buffer=(u32)buffer;page.capacity=sizeof(buffer);int count=0;
  do {require(DirectoryReadV2(dir,&page)==0,"paged v2 enumeration");count+=(int)page.count;}while(!page.done);
  return count;
}
static int child_run(int dir, u32 rights, const char* mode, const char* path) {
  const u32 offset = 0;
  return TestCreate(path, 1, strlen(mode) + 1, mode, &offset, dir, rights, 0, 0, 0, false);
}
static void result(int h, u32 reason) {
  require(h > 0, "child created with explicit grant");
  ProcessCompletion r; int status; u32 start = (u32)api(SYS_TICKS, 0, 0, 0);
  while ((status = GetProcessResult(h, &r)) == S_AGAIN &&
         (u32)api(SYS_TICKS, 0, 0, 0) - start < 600) Yield(1);
  require(status == 0 && r.reason == reason && !r.code,
          "child completed with expected typed result");
  require(Close(h) == 0, "close child observation");
}
static int anon_io_test(void);
static int uaccess_io_test(void);
static int child(void) {
  CliInfo info; char* argv[2];
  require(CliArguments(&info, argv, 2) == 1, "structured child arguments");
  StartInfo start;
  require(QueryStartInfo(&start) == 0 && start.policy == PROCESS_STRICT && !start.caps,
          "grant does not restore ambient caps");
  if (streq(argv[0], "anon-io")) return anon_io_test();
  if (streq(argv[0], "uaccess-io")) return uaccess_io_test();
  if (streq(argv[0], "no-directory")) { require(StartDirectory() == S_NOTFOUND, "no ambient startup directory"); return 0; }
  int dir = StartDirectory();
  require(dir > 0, "child receives directory context");
  require(GrantDirectory("/home/user", FS_READ | FS_LOOKUP) == S_DENIED &&
          TestRead("/home/user/contracts-persist.bin", output, sizeof(output)) == S_DENIED &&
          TestSync() == S_DENIED, "ambient paths and commit stay denied");
  require(OpenAt(dir, "../contracts-persist.bin", FS_READ, 0) == S_DENIED,
          "child cannot escape handed-in directory");
  int file = OpenAt(dir, "child", FS_READ, 0);
  require(file > 0 && TestFileReadAt(file, 0, output, 4) == 4 &&
          same(output, (const u8*)"safe", 4), "strict child reads granted file");
  if (streq(argv[0], "fault")) {
    int stage = TestFileStage(dir, "unpublished", 0);
    require(stage > 0 && TestFileWriteAt(stage, 0, "private", 7) == 7, "fault owns private pages");
    __asm__ volatile("ud2");
  }
  require(OpenAt(dir, "child", FS_WRITE, 0) == S_BADHANDLE &&
          RemoveAt(dir, "child", 0) == S_BADHANDLE &&
          TestFileStage(dir, "forbidden", 0) == S_BADHANDLE, "attenuated grant cannot mutate");
  require(Close(file) == 0 && Close(dir) == 0 && StartDirectory() == S_BADHANDLE,
          "closed startup grant is not recreated");
  return 0;
}
static int anon_mapping_test(void) {
  static_assert(SYS_ANON_MAP == 0x14e && SYS_ANON_UNMAP == 0x14f,
                 "anonymous memory wire IDs");
  SystemInfo system;
  StartInfo start;
  require(QuerySystemInfo(&system) == S_OK &&
          (system.features & FEATURE_ANON_MEMORY) && (system.features & FEATURE_ANON_LAZY) &&
          QueryStartInfo(&start) == S_OK && start.policy == PROCESS_STRICT,
          "anonymous memory advertised to strict processes");
  require(AnonMapStatus(AnonMap(0)) == S_INVALID && AnonMapStatus(AnonMap(0xffffffffu)) == S_INVALID &&
          AnonMapStatus(AnonMap(ANON_MAX_BYTES + 1)) == S_LIMIT &&
          AnonMapStatus(api_raw(SYS_ANON_MAP, 1, 1, 0)) == S_INVALID,
          "invalid sizes, overflow, quota and reserved map arguments");

  u8* first = map_test_pages(8193);
  const u32 second_base = AnonMap(1);
  require(first && !((u32)first & 4095) && (u32)first >= USER_DYNAMIC_BASE &&
          AnonMapStatus(second_base) == S_OK && second_base >= (u32)first + 12288,
          "independent aligned regions and rounded extent");
  volatile u8* second = (volatile u8*)second_base;
  require(!first[0] && !first[4095] && !first[4096] && !first[8192] && !*second,
          "all three pages and second region start zeroed");
  first[4095] = 0x56;
  first[4096] = 0x78;
  *second = 0x91;
  require(AnonMapStatus(AnonMap(ANON_PREFERRED_BYTES - 4096)) == S_LIMIT &&
          AnonUnmap(first + 4096) == S_INVALID &&
          api(SYS_ANON_UNMAP, (u32)first, 1, 0) == S_INVALID &&
          first[4095] == 0x56 && first[4096] == 0x78 && *second == 0x91,
          "partial or malformed unmap leaves both regions intact");
  u32 first_base = (u32)first;
  require(AnonUnmap(first) == S_OK, "release first region");
  require(api(SYS_LOG, first_base, 0, 1) == S_INVALID &&
          AnonUnmap((void*)first_base) == S_INVALID && *second == 0x91,
          "released address rejects access and double unmap");
  u8* replacement = map_test_pages(8193);
  require((u32)replacement == first_base && !replacement[4095] &&
          !replacement[4096] && *second == 0x91, "hole reused with clean pages");
  require(AnonUnmap(replacement) == S_OK && AnonUnmap((void*)(u32)second_base) == S_OK,
          "release independent regions");

  u32 regions[ANON_MAX_REGIONS];
  for (u32 i = 0; i < ANON_MAX_REGIONS; ++i) {
    const u32 base = AnonMap(1);
    require(AnonMapStatus(base) == S_OK, "reserve every anonymous region slot");
    regions[i] = base;
  }
  require(AnonMapStatus(AnonMap(1)) == S_LIMIT, "exact region quota");
  constexpr u32 boundarySlots[] = {0, 31, 32, 63, 64, 95, 96, ANON_MAX_REGIONS - 1};
  for (const u32 slot : boundarySlots) {
    *(volatile u8*)regions[slot] = (u8)(slot + 1);
  }
  for (const u32 slot : boundarySlots) {
    auto* address = (volatile u8*)regions[slot];
    require(AnonUnmap((void*)address) == S_OK && AnonMap(1) == regions[slot] &&
            AnonMapStatus(AnonMap(1)) == S_LIMIT && *address == 0, "reuse region slot with zero backing");
    *address = (u8)(slot + 1);
    for (const u32 other : boundarySlots) {
      require(*(volatile u8*)regions[other] == (u8)(other + 1), "independent IDs across bitmap words");
    }
  }
  /* Exit with the regions still mapped to exercise process-wide reclamation. */
  Log("ANON MAPPING PASS\n");
  return 0;
}

static volatile bool fallbackWorkersRelease;
static int fallback_worker(void* argument) {
  auto* sample = static_cast<threadprobe::StackSample*>(argument);
  require(sample->top() > USER_BASE && sample->top() <= USER_ARGUMENTS, "dynamic worker stack falls back below parameters");
  StartInfo info;
  require(QueryStartInfo(&info) == S_OK, "worker uaccess after fallback");
  while (!fallbackWorkersRelease) { Yield(1); }
  return 0;
}
static void fallback_space_test() {
  constexpr u32 Page = 4096;
  const u32 low = AnonMap(8 * Page);
  require(AnonMapStatus(low) == S_OK && low >= USER_BASE && low + 8 * Page <= USER_ARGUMENTS,
          "first-fit falls back below reserved argument and stack window");
  auto* bytes = (volatile u8*)low;
  require(bytes[0] == 0 && bytes[7 * Page] == 0, "fallback CPU first touch");
  bytes[0] = 0x42; bytes[7 * Page] = 0x75;
  auto* result = (StartInfo*)(low + Page - 8);
  require(QueryStartInfo(result) == S_OK && result->policy == PROCESS_STRICT, "fallback cross-page syscall preparation");
  require(pavonis::mprotect((void*)low, 2 * Page, MemoryProtection::Read) == S_OK &&
          QueryStartInfo(result) == S_INVALID &&
          pavonis::mprotect((void*)low, 2 * Page, MemoryProtection::ReadWrite) == S_OK,
          "fallback range protection and restoration");
  require(AnonUnmapRange((void*)(low + 2 * Page), 2 * Page) == S_OK, "fallback partial unmap");
  const u32 hole = AnonMap(2 * Page);
  require(hole == low + 2 * Page && *(volatile u8*)hole == 0, "fallback reuses a split hole");
  require(AnonUnmap((void*)low) == S_OK && QueryStartInfo((StartInfo*)hole) == S_OK &&
          AnonUnmap((void*)hole) == S_OK, "whole allocation unmap preserves independent hole owner");
  const u32 cache = AnonMap(8 * Page);
  require(cache == low, "fallback range is available again");
  *(volatile u8*)cache = 0x91;
  require(AnonSetPurgeable((void*)cache, true) == S_OK, "fallback cache participates in reclaim");
  Log("ANON FALLBACK CACHE READY\n");
  while (AnonQuery((void*)cache) != S_CHANGED) { Yield(1); }
  require(AnonLock((void*)cache) == S_OK && *(volatile u8*)cache == 0, "fallback purge and zero rebuild");
  Log("ANON FALLBACK PURGED\n");
  for (;;) {
    const u32 poll = AnonMap(Page);
    if (AnonMapStatus(poll) == S_NOMEM) { Yield(1); continue; }
    require(AnonMapStatus(poll) == S_OK && poll < USER_ARGUMENTS && AnonUnmap((void*)poll) == S_OK,
            "pressure reset leaves stack reserve unavailable");
    break;
  }
  require(AnonUnlock((void*)cache) == S_OK && AnonUnmap((void*)cache) == S_OK, "release rebuilt fallback cache");
  u32 originalTops[3]{};
  for (u32 round = 0; round < 2; ++round) {
    fallbackWorkersRelease = false;
    threadprobe::StackSample samples[3]{}; int tids[3]{};
    for (u32 i = 0; i < 3; ++i) {
      tids[i] = threadprobe::createCaptured(fallback_worker, samples[i]);
      require(tids[i] > 0, "create all workers after exhausting preferred region");
    }
    for (u32 i = 0; i < 3; ++i) {
      while (!samples[i].esp) { Yield(1); }
      if (!round) { originalTops[i] = samples[i].top(); }
      require(originalTops[i] == samples[i].top(), "worker slots keep identical ABI addresses after exit");
    }
    fallbackWorkersRelease = true;
    for (u32 i = 0; i < 3; ++i) {
      ThreadResult result;
      require(pavonis::thread::join(tids[i], &result, 200) == S_OK && result.code == 0 &&
              QueryStartInfo((StartInfo*)(originalTops[i] - 16)) == S_INVALID,
              "joined worker returns its stack mapping");
    }
    const u32 next = AnonMap(Page);
    require(next == low && AnonUnmap((void*)next) == S_OK, "released dynamic worker stacks return to anonymous search");
  }
  Log("ANON FALLBACK PASS\n");
}
static int anon_window_test() {
  const u32 base = AnonMap(ANON_PREFERRED_BYTES);
  const u32 fallback = AnonMap(1);
  require(base == USER_DYNAMIC_BASE && AnonMapStatus(fallback) == S_OK && fallback < USER_ARGUMENTS &&
          AnonUnmap((void*)fallback) == S_OK &&
          AnonMapStatus(AnonMap(ANON_MAX_BYTES + 1)) == S_LIMIT, "full window and one-byte excess");
  require(AnonUnmap((void*)(base + 1)) == S_INVALID &&
          AnonUnmap((void*)USER_ARGUMENTS) == S_INVALID &&
          AnonUnmap((void*)USER_DYNAMIC_END) == S_INVALID, "unaligned and external unmap rejected");

  constexpr u32 tableBytes = 4 * 1024 * 1024;
  const u32 boundary = (base / tableBytes + 1) * tableBytes;
  auto* first = (volatile u8*)base;
  auto* tail = (volatile u8*)(USER_DYNAMIC_END - 1);
  require(*first == 0 && *tail == 0, "first and last pages start zeroed");
  *first = 0x37;
  *tail = 0x83;
  auto* across = (StartInfo*)(boundary - 8);
  require(QueryStartInfo(across) == S_OK && across->policy == PROCESS_STRICT &&
          *first == 0x37 && *tail == 0x83, "sparse high pages and cross-PDE syscall buffer");
  require(api(SYS_LOG, USER_DYNAMIC_END - 1, 0, 2) == S_INVALID &&
          api(SYS_LOG, USER_DYNAMIC_END, 0, 1) == S_INVALID, "reject buffers reaching KMAP");

  Log("ANON WINDOW RESIDENT\n");
  Yield(50);
  fallback_space_test();
  const u32 start = (u32)api(SYS_TICKS, 0, 0, 0);
  const int releaseStatus = AnonUnmap((void*)base);
  const u32 ticks = (u32)api(SYS_TICKS, 0, 0, 0) - start;
  require(releaseStatus == S_OK && AnonMap(1) == base, "full release returns virtual space");
  require(*first == 0 && AnonUnmap((void*)base) == S_OK, "first-fit reuse returns a zeroed page");
  char timing[16];
  number(ticks, timing);
  Log("ANON WINDOW UNMAP TICKS "); Log(timing); Log("\n");
  Log("ANON D QUOTA PASS\n");
  return 0;
}
static int anon_io_test(void) {
  int dir = StartDirectory();
  int file = OpenAt(dir, "phase-d-anon.bin", FS_READ | FS_WRITE, OPEN_CREATE | OPEN_EXCLUSIVE);
  u8* in = map_test_pages(8192);
  u8* out = map_test_pages(8192);
  require(dir > 0 && file > 0 && in && out, "explicit grant and anonymous buffers");
  for (u32 i = 0; i < 32; i++) in[4080 + i] = (u8)(i * 13);
  require(TestFileWriteAt(file, 0, in + 4080, 32) == 32 &&
          TestFileReadAt(file, 0, out + 4080, 32) == 32 &&
          same(in + 4080, out + 4080, 32), "cross-page anonymous file I/O");
  PipePair pipe;
  require(PipeCreate(32, &pipe) == S_OK &&
          StreamWrite(pipe.write, out + 4080, 32) == 32 &&
          StreamRead(pipe.read, out + 4112, 32) == 32 &&
          same(in + 4080, out + 4112, 32), "anonymous buffers work with streams");
  u8* untouched = map_test_pages(4096);
  out[0] = out[1] = 1;
  require(StreamWrite(pipe.write, untouched, 2) == 2 && StreamRead(pipe.read, out, 2) == 2 &&
          !out[0] && !out[1] && AnonUnmap(untouched) == S_OK, "syscall input from an untouched page reads zeros");
  require(Close(pipe.read) == S_OK && Close(pipe.write) == S_OK &&
          Close(file) == S_OK && RemoveAt(dir, "phase-d-anon.bin", 0) == S_OK &&
          Close(dir) == S_OK, "file and pipe resources released");
  require(AnonUnmap(out) == S_OK && AnonUnmap(in) == S_OK, "unmap I/O buffers");
  Log("ANON I/O PASS\n");
  return 0;
}
static int uaccess_io_test(void) {
  int dir = StartDirectory();
  u8* buffer = map_test_pages(8192);
  u8* edge = map_test_pages(4096);
  require(dir > 0 && buffer && edge, "uaccess workspace and test pages");

  StartInfo* cross = (StartInfo*)(buffer + 4092);
  require(QueryStartInfo(cross) == S_OK && cross->policy == PROCESS_STRICT,
          "query writes across mapped pages");
  u8* tail = edge + 4092;
  memset(tail, 0x9b, 4);
  require(QueryStartInfo((StartInfo*)tail) == S_INVALID && tail[0] == 0x9b &&
          QueryStartInfo((StartInfo*)USER_ARGUMENTS) == S_INVALID &&
          QueryStartInfo((StartInfo*)0xfffffff8u) == S_INVALID,
          "bad tail, read-only output and overflow rejected before writing");

  OpenRequest* request = (OpenRequest*)(buffer + 4092);
  memcpy(tail, "uae", 4);
  *request = (OpenRequest){(u32)tail, FS_READ | FS_WRITE, OPEN_CREATE | OPEN_EXCLUSIVE};
  int file = api(SYS_OPEN_AT, dir, (u32)request, sizeof(*request));
  require(file > 0, "cross-page request with path NUL at page end");
  tail[3] = 'x';
  require(api(SYS_OPEN_AT, dir, (u32)request, sizeof(*request)) == S_INVALID &&
          OpenAt(dir, "uaex", FS_READ, 0) == S_NOTFOUND,
          "unterminated nested path stops at the unmapped page");

  require(TestFileWriteAt(file, 0, "seed", 4) == 4 &&
          TestFileWriteAt(file, 0, tail, 8) == S_INVALID &&
          TestFileReadAt(file, 0, buffer + 4094, 4) == 4 &&
          same(buffer + 4094, (const u8*)"seed", 4),
          "bad nested write leaves file intact and cross-page read works");
  tail[0] = 0x7a;
  require(TestFileReadAt(file, 0, tail, 8) == S_INVALID && tail[0] == 0x7a,
          "bad nested read preserves destination even for a short file");
  DirPageV2 page{sizeof(page),2};page.buffer=(u32)tail;page.capacity=280;page.count=0x1234;page.done=0x5678;
  require(DirectoryReadV2(dir,&page)==S_INVALID&&!page.cursor&&page.count==0x1234&&page.done==0x5678,"v2 invalid nested directory output");

  PipePair pipe;
  require(PipeCreate(16, &pipe) == S_OK && StreamWrite(pipe.write, "pipe", 4) == 4 &&
          StreamRead(pipe.read, tail, 8) == S_INVALID && tail[0] == 0x7a &&
          StreamRead(pipe.read, buffer + 4094, 4) == 4 &&
          same(buffer + 4094, (const u8*)"pipe", 4), "bad pipe read consumes no input");
  require(StreamWrite(pipe.write, tail, 8) == S_INVALID &&
          StreamRead(pipe.read, buffer, 8) == S_AGAIN,
          "bad pipe write produces no output");
  require(Close(pipe.read) == S_OK && Close(pipe.write) == S_OK && Close(file) == S_OK &&
          RemoveAt(dir, "uae", 0) == S_OK && Close(dir) == S_OK, "uaccess fixture cleanup");
  require(AnonUnmap(edge) == S_OK && AnonUnmap(buffer) == S_OK, "unmap uaccess buffers");
  return 0;
}
static int anon_oom_test(int fault) {
  u8* edge = map_test_pages(3 * 4096);
  PipePair pipe;
  require(edge && PipeCreate(16, &pipe) == S_OK &&
          StreamWrite(pipe.write, "queued!!", 8) == 8, "prepare OOM fixtures");
  u8* tail = edge + 4092;
  memset(tail, 0x5a, 4);
  if (fault) {
    Log("ANON EXPECT FIRST-TOUCH OOM FAULT\n");
    ((volatile u8*)edge)[4096] = 1;
    require(0, "user fault returned after physical OOM");
  }
  int status = StreamRead(pipe.read, tail, 8);
  // 可写副本和普通镜像不应注入；宿主单独断言此分支，验证探针隔离。
  if (status == 8) {
    require(same(tail, (const u8*)"queued!!", 8), "uninjected read succeeds");
    Log("ANON UNINJECTED PASS\n");
    return 0;
  }
  require(status == S_NOMEM && tail[0] == 0x5a && tail[3] == 0x5a,
          "syscall OOM leaves mapped output prefix unchanged");
  u8 data[8];
  require(StreamRead(pipe.read, data, 8) == 8 && same(data, (const u8*)"queued!!", 8),
          "syscall OOM consumes no queued bytes");
  Log("ANON OOM PASS\n");
  return 0;
}

extern int file_io_probe();
int main(void) {
  static CliInfo captured; char* captureArgs[17];
  if(CliArguments(&captured,captureArgs,17)>0 && (streq(captureArgs[0],"fixture") || (captureArgs[0][0]=='c' && captureArgs[0][1]=='-'))) return file_io_probe();
  if (streq(Arguments(), "memory-save") || streq(Arguments(), "memory-read")) {
    static const u8 expected[] = {0, 0x7f, 0xff, '\n', 'G', 0, '3'};
    const char* path = "/home/user/memory-persist.bin";
    if (streq(Arguments(), "memory-save")) {
      require(TestWrite(path, expected, sizeof(expected)) == S_OK && TestSync() == S_OK,
              "commit memory fixture bytes");
      Log("MEMORY SAVE PASS\n");
    } else {
      u8 data[8];
      require(TestRead(path, data, sizeof(data)) == sizeof(expected) &&
              same(data, expected, sizeof(expected)), "cold boot bytes match");
      Log("MEMORY READ PASS\n");
    }
    return 0;
  }
  if (streq(Arguments(), "anon-d-quota")) { return anon_window_test(); }
  if (streq(Arguments(), "anon-map")) return anon_mapping_test();
  if (streq(Arguments(), "anon-oom")) return anon_oom_test(0);
  if (streq(Arguments(), "anon-fault-oom")) return anon_oom_test(1);
  if (streq(Arguments(), "anon-fault")) {
    const u32 base = AnonMap(4096);
    require(AnonMapStatus(base) == S_OK, "reserve region to release before fault");
    map_test_pages(8192);
    *(volatile u8*)base = 0x5a;
    require(AnonUnmap((void*)base) == S_OK,
            "release one region while keeping another live");
    Log("ANON EXPECT RELEASED PAGE FAULT\n");
    *(volatile u8*)(u32)base = 1;
    require(0, "released mapping still writable");
  }
  if (streq(Arguments(), "anon-parent")) {
    int dir = GrantDirectory("/home/user", FS_WORKSPACE_RIGHTS);
    require(dir > 0, "grant private test workspace");
    result(child_run(dir, FS_READ | FS_WRITE | FS_LOOKUP | FS_CREATE | FS_REMOVE,
                     "anon-io", "/boot/fstest.xqtb"), PROCESS_EXITED);
    require(Close(dir) == S_OK, "parent closes directory grant");
    Log("ANON PARENT PASS\n");
    return 0;
  }
  if (streq(Arguments(), "reboot")) {
    int home = GrantDirectory("/home/user", FS_READ | FS_LOOKUP);
    int file = OpenAt(home, "contracts-file-save.bin", FS_READ, 0);
    for (u32 i = 0; i < 257; i++) bytes[i] = (u8)(i * 19 + 7);
    require(home > 0 && file > 0 && TestFileReadAt(file, 0, output, 258) == 257 &&
            same(bytes, output, 257), "cold boot retains the newly published version");
    require(Close(file) == 0 && Close(home) == 0, "cold boot handles released");
    Log("FILESYS REBOOT PASS\n"); return 0;
  }
  if (!streq(Arguments(), "suite")) return child();
  int home=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);require(home>0,"home grant");
  int dir=OpenAtV2(home,"contracts-files",FS_WORKSPACE_RIGHTS,OPEN_CREATE|OPEN_EXCLUSIVE|OPEN_DIRECTORY);
  require(dir>0,"private suite directory");
  FileStat old{};old.length=0x12345678;
  require(api(SYS_FILE_STAT,dir,(u32)&old,sizeof(old))==S_NOTSUPPORTED&&old.length==0x12345678,"v1 rejected without output mutation");
  require(OpenAtV2(dir,"..",FS_LOOKUP,OPEN_DIRECTORY)==S_DENIED,"beneath grant");
  int file=OpenAtV2(dir,"range",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  require(file>0&&FileWriteAtV2(file,65535,"XY",2)==2&&FileWriteAtV2(file,0xffffffffull,"Z",1)==1,"file offsets are wide");
  FileStatV2 before{},after{};require(FileGetStatV2(file,&before)==0&&before.length==0x100000000ull,"wide stat");
  require(FileReadAtV2(file,65534,output,3)==3&&!output[0]&&output[1]=='X'&&output[2]=='Y',"sparse zero and data");
  int stage=FileStageV2(dir,"range",file,before.change);CommitInfoV2 commit{};
  require(stage>0&&FileWriteAtV2(stage,0,"replacement",11)==11&&FilePublishV2(stage,&commit)==0&&commit.published&&!commit.durable,"replace while old handle lives");
  require(FileReadAtV2(file,65535,output,2)==2&&output[0]=='X'&&output[1]=='Y',"old inode stays readable");
  require(FileCommitV2(stage,&commit)==0&&commit.durable&&commit.commit_sequence&&FileCommitV2(stage,&commit)==0,"repeat commit");
  Close(stage);Close(file);
  file=OpenAtV2(dir,"range",FS_READ|FS_WRITE);require(file>0&&FileGetStatV2(file,&before)==0&&before.length==11,"new inode selected");
  stage=FileStageV2(dir,"range",file,before.change);
  require(stage>0&&FileWriteAtV2(file,0,"changed",7)==7&&FilePublishV2(stage,&commit)==S_CHANGED&&!commit.published,"observation conflict");Close(stage);Close(file);
  int count=entries(dir);stage=FileStageV2(dir,"private",0,0,FILE_STAGE_EXPECT_ABSENT);
  require(stage>0&&FileWriteAtV2(stage,0,"hidden",6)==6&&entries(dir)==count&&TestSync()==0&&OpenAtV2(dir,"private",FS_READ)==S_NOTFOUND,"stage hidden across commit");Close(stage);
  file=OpenAtV2(dir,"child",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);require(file>0&&FileWriteAtV2(file,0,"safe",4)==4,"child fixture");Close(file);
  const u32 limit = handle_fixture::capacity();
  u32 full = 0;
  while (full < limit && (held[full] = api(SYS_DUP,dir,FS_LOOKUP,0)) > 0) { ++full; }
  require(full<limit&&held[full]==S_LIMIT&&OpenAtV2(dir,"no-leak",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE)==S_LIMIT,"handle reservation before create");
  for(u32 i=0;i<full;++i)Close(held[i]);require(OpenAtV2(dir,"no-leak",FS_READ)==S_NOTFOUND,"no leaked create");
  int narrow = api(SYS_DUP, (u32)dir, FS_READ|FS_LOOKUP|FS_ENUM|FS_DELEGATE, 0);
  require(narrow > 0 && child_run(narrow,FS_WRITE|FS_LOOKUP,"read","/boot/fstest.xqtb") == S_BADHANDLE,"launch cannot amplify grant rights");
  Close(narrow);
  result(child_run(0,0,"no-directory","/boot/fstest.xqtb"),PROCESS_EXITED);
  result(child_run(dir,FS_READ|FS_LOOKUP|FS_ENUM,"read","/boot/fstest.xqtb"),PROCESS_EXITED);
  result(child_run(dir,FS_READ|FS_WRITE|FS_LOOKUP|FS_CREATE,"fault","/boot/fstest.xqtb"),PROCESS_FAULTED);
  require(OpenAtV2(dir,"unpublished",FS_READ)==S_NOTFOUND,"fault aborts stage");
  result(child_run(dir,FS_READ|FS_WRITE|FS_LOOKUP|FS_ENUM|FS_CREATE|FS_REMOVE,"uaccess-io","/boot/fstest.xqtb"),PROCESS_EXITED);
  require(RemoveAt(dir,"child",0)==0&&RemoveAt(dir,"range",0)==0,"remove suite files");Close(dir);require(RemoveAt(home,"contracts-files",1)==0,"remove suite directory");
  int boot=GrantDirectory("/boot",FS_READ|FS_LOOKUP);require(boot>0&&OpenAtV2(boot,"README.TXT",FS_READ)==S_NOTFOUND,"ext2 case sensitive");
  file=OpenAtV2(boot,"readme.txt",FS_READ);require(file>0&&FileReadAtV2(file,0,output,31)==31,"system ext2 read");Close(file);Close(boot);
  for(u32 i=0;i<257;++i)bytes[i]=(u8)(i*19+7);
  require(TestWrite("/home/user/contracts-file-save.bin",bytes,257)==0&&TestSync()==0,"cold fixture commit");Close(home);
  Log("FILESYS SUITE PASS checks=");char text[16];number(checks,text);Log(text);Log("\n");return 0;
}
