#ifndef PAVONIS_TERMINAL_H
#define PAVONIS_TERMINAL_H
#include "filesys.h"
#include "api.h"
#include "task/wait.h"
#ifdef __cplusplus
extern "C" {
#endif
int terminal_bind_interactive(void*,HandleTable&,u32,u32,CliInfo*,bool,u32,bool direct = false);
int terminal_call(HandleTable&, u32, u32, const TerminalRequest*, u32* user_pd, bool blockingRead = false);
#ifdef __cplusplus
}
#endif
namespace terminal {
int bindDisplay(HandleTable&,u32 pid,const ConsoleView&);
int validateDisplay(HandleTable&,u32 pid,const ConsoleRegion&);
u32 binding();
int reserveJob(u32 session, u32 shell, u32 join, void*& binding);
void abortJob(void* binding);
int startJob(u32 session, u32 shell, u32 group, bool foreground);
int cancelJob(u32 session, u32 shell, u32 group);
int takeInterrupt(u32 session, u32 shell);
void commitJob(void* binding, u32 group, u32 record);
int prepareCreate(HandleTable&, u32 owner, const ProcessCreateSpec&, void*& session, u32& id, u32& manager);
int prepareChild(HandleTable&, const ProcessCreateSpec&, u32 session, u32 group, void*& binding, u32& roles);
bool isForeground(void* session, u32 group);
void processStarted(u32 session, u32 group);
void jobChanged(u32 session, u32 pid);
bool protectsShell(u32 session, u32 pid);
u32 processFinished(u32 session, u32 group, const ProcessCompletion& result, bool& inputCanceled);
void created(void*, u32 pid);
struct ControlIdentity { u32 index, generation; };
ControlIdentity controlIdentity(void* session);
void completionPublished(ControlIdentity control, u32 pid);
int consoleReady(const Object& control, const ConsoleWaitRequest& request,
                 u32 shellPid, u32 completed);
bool armConsoleKeyboard(task::WaitKey key);
void disarmConsoleKeyboard(task::WaitKey key);
void keyboardQueued();
#ifdef PAVONIS_SHELL_BRIDGE
void consoleSelfTest();
#endif
void wakeWaiter(u32 object, task::WaitReason reason);
void release(const Object& object);
void close(const Object& object);
}
#endif
