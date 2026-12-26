#ifndef SINO_TERMINAL_H
#define SINO_TERMINAL_H
#include "filesys.h"
#include "interactive.h"
#include "task/wait.h"
#ifdef __cplusplus
extern "C" {
#endif
int terminal_bind_interactive(void*,Handle*,u32,u32,CliInfo*,bool,u32,bool direct = false);
int terminal_call(Handle*, u32, u32, const TerminalRequest*, u32* user_pd);
#ifdef __cplusplus
}
#endif
namespace terminal {
int reserveJob(u32 session, u32 shell, void*& binding);
void abortJob(void* binding);
int startJob(u32 session, u32 shell, u32 group);
void commitJob(void* binding, u32 group, u32 record);
int prepareCreate(Handle*, u32 owner, const ProcessCreateSpec&, CliInfo&, void*& session, u32& parent, u32& id, u32& manager);
int prepareChild(Handle*, const ProcessCreateSpec&, u32 session, u32 group, void*& binding, u32& roles);
bool isForeground(void* session, u32 group);
void processStarted(u32 session, u32 group);
bool protectsShell(u32 session, u32 pid);
u32 processFinished(u32 session, u32 group, const ProcessCompletion& result);
void created(void*, Handle*, const ProcessCreateSpec&, u32 pid, int status);
struct ControlIdentity { u32 index, generation; };
ControlIdentity controlIdentity(void* session);
void completionPublished(ControlIdentity control, u32 pid);
int consoleReady(const Object& control, const ConsoleWaitRequest& request,
                 u32 shellPid, u32 childPid, u32 completed);
bool armConsoleKeyboard(task::WaitKey key);
void disarmConsoleKeyboard(task::WaitKey key);
void keyboardQueued();
#ifdef SINO_SHELL_BRIDGE
void consoleSelfTest();
#endif
void wakeWaiter(u32 object, task::WaitReason reason);
void release(const Object& object);
void close(const Object& object);
}
#endif
