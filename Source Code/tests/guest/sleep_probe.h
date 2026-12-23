#include "process_create.h"
#ifndef SINO_SLEEP_PROBE_H
#define SINO_SLEEP_PROBE_H
namespace sleepprobe {
static void require(bool ok) { if (!ok) { Log("SLEEP PROBE FAIL\n"); Exit(1); } }
static int gate;
static int target(void*) { return api_wait(SYS_EVENT_WAIT_BLOCK, gate, nullptr, 0, 0); }
static int run(const char* mode) {
  if (streq(mode, "/sleep-terminal-child")) {
    int client;
    while ((client = TerminalCurrent()) < 0) { Yield(0); }
    char byte;
    return TerminalReadBlocking(client, &byte, 1, 0);
  }
  if (streq(mode, "/sleep-terminal")) {
    int control = TerminalCreate(80, 25);
    int child = TestSpawn("/boot/probe.snx", "/sleep-terminal-child");
    require(control > 0 && child > 0 && TerminalForeground(control, child) > 0);
    ProcessCompletion result;
    return WaitProcess(child, &result, 0);
  }
  if (streq(mode, "/sleep-completion")) {
    int child = TestSpawn("/boot/spin.snx", ""); require(child > 0);
    ProcessCompletion result; return WaitProcess(child, &result, 0);
  }
  if (streq(mode, "/sleep-join")) {
    gate = api(SYS_EVENT_CREATE, 0, 0, 0); require(gate > 0);
    int tid = sino::thread::create(target, nullptr); require(tid > 0);
    ThreadResult result; return sino::thread::join(tid, &result, 0);
  }
  if (streq(mode, "/sleep-group")) {
    const char* args = "/sleep-pipe"; const u32 offset = 0;
    const RunSpec spec = {sizeof(spec), 1, 0, (u32)"/boot/probe.snx", 1,
      12, (u32)args, (u32)&offset, 0, 0, 0, 0};
    require(TestStart(&spec) > 0);
    volatile u8* page = (volatile u8*)AnonMap(4096); require(AnonMapStatus((u32)page) == S_OK); *page = 1;
  }
  PipePair pipe; require(PipeCreate(1, &pipe) == S_OK);
  char byte; return StreamReadBlocking(pipe.read, &byte, 1, 0);
}
}
#endif
