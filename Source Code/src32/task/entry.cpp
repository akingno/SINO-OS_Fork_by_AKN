#include "internal.h"

// 只在 ABI 边界保留旧链接符号，算法和私有状态均在 namespace task。
extern "C" {
  u32 process_faults, process_switches, process_exits;
  u32 process_retirements[PROCESS_TIMEOUT + 1];
  void process_init() { task::init(); }
  int process_launch_console() { return task::launchConsole(); }
  void process_completion_release(int a0) { task::completionRelease(a0); }
  void process_pipe_wake(const Object* a0) { task::pipeWake(a0); }
#ifdef PAVONIS_SHELL_BRIDGE
  int process_launch(const char * a0, u32 a1) { return task::launch(a0, a1); }
  int process_launch_args(const char * a0, u32 a1, const char * a2) { return task::launchArgs(a0, a1, a2); }
  int process_launch_strict(const char * a0, const char * a1) { return task::launchStrict(a0, a1); }
  int process_run_result(HandleTable& a0, u32 a1, RunResult * a2) { return task::runResult(a0, a1, a2); }
  int process_run_read(HandleTable& a0, u32 a1, u32 a2, void * a3, u32 a4) { return task::runRead(a0, a1, a2, a3, a4); }
  int process_cancel_owned(HandleTable& a0, u32 a1) { return task::cancelOwned(a0, a1); }
  int process_run_start(HandleTable& owner, const RunSpec* spec, u32 dir, u32 rights) { return task::runStart(owner, spec, dir, rights); }
  void process_run_limits(RunLimits * a0) { task::runLimits(a0); }
  int process_list(ProcessSnapshot * a0, u32 a1) { return task::list(a0, a1); }
  int process_kill(u32 a0) { return task::kill(a0); }
#endif
  int process_alive(u32 a0) { return task::alive(a0); }
  int process_interrupt(Frame * a0) { return task::interrupt(a0); }
  void process_tick(Frame* frame) { task::tick(frame); }
}
