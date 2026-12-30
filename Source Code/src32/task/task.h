#ifndef PAVONIS_TASK_H
#define PAVONIS_TASK_H
#include "../api.h"
#include "../run_protocol.h"
#include "../kernel.h"
#include "../object.h"
// Kernel-only snapshot for the development bridge; not a Ring 3 ABI.
struct ProcessSnapshot { u32 pid, state, threads, pages; char name[32]; i32 exit_code; };
#ifdef __cplusplus
extern "C" {
#endif
extern u32 process_faults, process_switches, process_exits;
extern u32 process_retirements[PROCESS_TIMEOUT + 1];
void process_init(void);
int process_launch_console(void);
void process_completion_release(int);
void process_pipe_wake(const Object*);
#ifdef PAVONIS_SHELL_BRIDGE
int process_launch(const char *, u32);
int process_launch_args(const char *, u32, const char *);
int process_launch_strict(const char *, const char *);
int process_run_result(HandleTable&, u32, RunResult *);
int process_run_read(HandleTable&, u32, u32, void *, u32);
int process_cancel_owned(HandleTable&, u32);
int process_run_start(HandleTable&, const RunSpec*, u32, u32);
void process_run_limits(RunLimits *);
int process_list(ProcessSnapshot *, u32);
int process_kill(u32);
#endif
int process_alive(u32);
int process_interrupt(Frame *);
void process_tick(Frame*);
#ifdef __cplusplus
}
namespace mm { struct AddressSpace; }
namespace task {
ObjectCleanup* objectCleanupOwner();
void threadStorageSelfTest();
void endSession(u32 identity);
bool jobPending();
void jobResumed(u32 record);
void jobStopped(u32 record, u32 detail);
bool groupReadyToStart(u32 session, u32 group, u32 members);
void setGroupStopped(u32 session, u32 group, bool stopped);
int cancelGroup(u32 session, u32 group, bool input);
#ifdef PAVONIS_SHELL_BRIDGE
void testJobPools(const char* phase, u32 shell, u32 group, u32 members);
bool testContinueReady();
bool testStopGroup(u32 pid, bool stop);
bool testProtectReclaimHarness(u32 pid);
bool testTransactionHold(u32 kind, u32 phase);
bool testCleanupHold(u32 pid);
#endif
void handleClosed(HandleTable& table, u32 handle, u32 object);
// Borrow the current process's VMA tree while its address space stays bound.
mm::AddressSpace* userAddressSpace(const u32* pd);
u32 userAccessEpoch();
int awaitUserAccess();
int prepareUserPage(u32* pd, u32 page, bool write);
void diagnosticStack(u32& bottom,u32& top);
void terminalForeground(u32 pid, bool foreground);

}
#endif
#endif
