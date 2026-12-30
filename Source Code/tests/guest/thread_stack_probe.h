#pragma once
#include "../../user/platform/include/stream.h"
#include "thread_probe.h"

namespace threadprobe::stacktest {
namespace thread = pavonis::thread;
static volatile u32 worker_done;
static threadprobe::StackSample worker_stack;

static void require(int condition, const char* why) {
  if (condition) return;
  Log("THREAD STACK SELFTEST FAIL: ");
  Log(why);
  Log("\n");
  Exit(1);
}

static int worker(void* arg) {
  const u32 top = static_cast<threadprobe::StackSample*>(arg)->top();
  StartInfo info;
  const u32 stackAddress = (u32)&info;
  require(top > USER_MAIN_STACK_TOP && top <= threadprobe::WorkerWindowEnd &&
          stackAddress >= top - threadprobe::StackBytes && stackAddress < top,
          "worker local uses its sampled stack");
  worker_done = QueryStartInfo(&info) == S_OK && info.policy == PROCESS_STRICT;
  return S_OK;
}

static void waitForPressure(bool low) {
  const u32 begin = StreamTicks();
  for (;;) {
    // Read-only trusted probe handshake: no transient mapping changes the sample.
    if ((api(SYS_TICKS, 0x915, 0, 0) != 0) == low) { return; }
    require(StreamTicks() - begin < 900, "host resource sample timed out");
    Yield(1);
  }
}

static int sampleWorker() {
  worker_done = 0;
  const int tid = threadprobe::createCaptured(worker, worker_stack);
  ThreadResult result;
  require(tid > 0 && thread::join(tid, &result, 100) == S_OK && result.code == S_OK && worker_done,
          "sample worker ran and was joined");
  return tid;
}

static void checkDetached(thread::Entry dataEntry) {
  worker_done = 0;
  require(thread::create(dataEntry, nullptr, ThreadCreateFlags::Detached) == S_INVALID &&
          createCaptured(worker, worker_stack, ThreadCreateFlags::Detached) > 0,
          "thread entry remains code-only");
  const u32 begin = StreamTicks();
  while (!worker_done && StreamTicks() - begin < 100) Yield(1);
  require(worker_done, "worker uses relocated stack");
}

static bool matches(const char* mode) {
  return streq(mode, "oom-stack-publish") || streq(mode, "oom-stack-data") ||
         streq(mode, "oom-vma-stack") || streq(mode, "oom-vma-guard");
}

static int run(const char* mode) {
  const bool objectFailure = streq(mode, "oom-stack-publish");
  const int original = sampleWorker();
  const u32 top = worker_stack.top();
  Log("VMA STACK BASELINE\n");
  waitForPressure(true);
  require(threadprobe::createCaptured(worker, worker_stack) == (objectFailure ? S_LIMIT : S_NOMEM),
          "worker create returns the injected error");
  Log("VMA STACK FAILED\n");
  waitForPressure(false);
  const int retry = sampleWorker();
  require(worker_stack.top() == top && (u32)retry == (u32)original + 2048,
          "retry reuses the same stack and thread slot without consuming a TID");
  Log("VMA STACK RETRY PASS\n");
  return 0;
}

}
