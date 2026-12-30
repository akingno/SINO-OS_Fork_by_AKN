#include "file_fixture.h"
#include "process_create.h"
#include "sdk.h"
#include "handle_fixture.h"
#include "pid_probe.h"
namespace pidprobe {
namespace {
constexpr u32 PidSlotMask = (1u << 7) - 1;

void require(bool ok, const char* why) {
  if (!ok) { Log("USER PROBE FAIL: identifiers "); Log(why); Log("\n"); Exit(1); }
}
int worker(void*) { return 29; }
void history() {
  int old = TestSpawn("/boot/probe.xqtb", "/pid-child-exit");
  ProcessCompletion before;
  require(old > 0 && WaitProcess(old, &before, 100) == S_OK && before.code == 73,
          "historical child result");
  int next = TestSpawn("/boot/probe.xqtb", "/pid-child-spin");
  require(next > 0 && ManageProcess(before.pid) == S_NOTFOUND, "finished PID is no longer manageable");
  ProcessCompletion after;
  require(GetProcessResult(next, &after) == S_AGAIN, "old PID cannot cancel new life");
  require(TestCancel(next) == S_OK && WaitProcess(next, &after, 100) == S_OK &&
          after.reason == PROCESS_CANCELED && after.pid != before.pid &&
          (after.pid & PidSlotMask) == (before.pid & PidSlotMask), "same slot, distinct life");
  ProcessCompletion again;
  require(GetProcessResult(old, &again) == S_OK && again.pid == before.pid &&
          again.code == 73 && again.reason == PROCESS_EXITED, "history stays bound");
  require(Close(old) == S_OK && TestCancel(old) == S_BADHANDLE && Close(next) == S_OK,
          "stale completion handle denied");
}
void shellFile() {
  int directory = GrantDirectory("/boot", FS_READ | FS_LOOKUP);
  int file = OpenAt(directory, "readme.txt", FS_READ, 0);
  char byte;
  require(directory > 0 && file > 0 && TestFileReadAt(file, 0, &byte, 1) == 1 &&
          Close(file) == S_OK && Close(directory) == S_OK, "directory/file workload");
}
void pipes() {
  PipePair pair;
  require(PipeCreate(16, &pair) == S_OK, "pipe create");
  const char data[] = "x";
  char out;
  require(api(SYS_STREAM_WRITE, pair.write, (u32)data, 1) == 1 &&
          api(SYS_STREAM_READ, pair.read, (u32)&out, 1) == 1 && out == 'x' &&
          Close((int)pair.read) == S_OK && Close((int)pair.write) == S_OK, "pipe transfer/close");
}
void events() {
  int handle = pavonis::event::create();
  int duplicate = api(SYS_DUP, (u32)handle, 1, 0);
  require(handle > 0 && duplicate > 0 && pavonis::event::set(handle, true) == S_OK &&
          pavonis::event::wait(duplicate) == S_OK && Close(handle) == S_OK &&
          Close(duplicate) == S_OK, "Event dup/set/wait/close");
  const u32 limit = handle_fixture::capacity();
  char capacity[16]{};
  number(limit, capacity);
  Log("IDENTIFIER HANDLE CAPACITY "); Log(capacity); Log("\n");
  int held[handle_fixture::SlotMask];
  for (u32 i = 0; i < limit - 1; ++i) {
    held[i] = pavonis::event::create();
    require(held[i] > 0, "fill handles");
  }
  require(pavonis::event::create() == S_LIMIT, "object allocation followed by handle rollback");
  for (u32 i = 0; i < limit - 1; ++i) { require(Close(held[i]) == S_OK, "close full table"); }
}
void threads() {
  ThreadResult result;
  int tid = pavonis::thread::create(worker, nullptr);
  require(tid > 0 && pavonis::thread::join(tid, &result, 100) == S_OK && result.code == 29,
          "joinable thread workload");
  tid = pavonis::thread::create(worker, nullptr, ThreadCreateFlags::Detached);
  require(tid > 0, "detached thread workload");
  Yield(3);
}
}
bool matches(const char* mode) {
  return streq(mode, "/pid-history") || streq(mode, "/pid-child-exit") ||
         streq(mode, "/pid-child-spin") || streq(mode, "/pid-shell-file") ||
         streq(mode, "/pid-pipe") || streq(mode, "/pid-event") || streq(mode, "/pid-thread");
}
int run(const char* mode) {
  if (streq(mode, "/pid-child-exit")) { return 73; }
  if (streq(mode, "/pid-child-spin")) { for (;;) { Yield(1); } }
  if (streq(mode, "/pid-history")) { history(); }
  else if (streq(mode, "/pid-shell-file")) { shellFile(); }
  else if (streq(mode, "/pid-pipe")) { pipes(); }
  else if (streq(mode, "/pid-event")) { events(); }
  else if (streq(mode, "/pid-thread")) { threads(); }
  else { require(false, "unknown mode"); }
  Log("IDENTIFIER PROBE PASS "); Log(mode); Log("\n");
  return 0;
}
}
