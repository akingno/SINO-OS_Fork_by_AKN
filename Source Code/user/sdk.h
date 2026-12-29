#ifndef PAVONIS_SDK_H
#define PAVONIS_SDK_H
#include "../src32/api.h"
#include "directory_v2.h"
#include "file_v2.h"
#ifdef __cplusplus
extern "C" {
#endif
void *memcpy(void *, const void *, u32);
void *memset(void *, int, u32);
u32 strlen(const char *);
int streq(const char *, const char *);
void number(u32, char *);
void *malloc(u32 bytes);
void free(void *pointer);
void *calloc(u32 count, u32 bytes);
void *realloc(void *pointer, u32 bytes);
u32 malloc_size(const void *pointer);
// Borrowed until the next environment mutation. Concurrent readers should
// use ExportEnvironment and free the returned vector once.
char* getenv(const char* key);
int setenv(const char* key, const char* value, int overwrite);
int unsetenv(const char* key);
int ExportEnvironment(char*** out);
static inline const StartupInfo* StartupVector() {
  const auto* d = (const StartupInfo*)(USER_ARGUMENTS+STARTUP_INFO_OFFSET);
  return d->size==sizeof(*d) && d->version==1 ? d : nullptr;
}
// nullptr inherits the current environment. {nullptr} requests an empty one.
int CreateProcessVector(const ProcessCreateSpec*, u32* pid, u32 argc,
                        const char* const* argv, const char* const* envp=nullptr);
static inline u32 api_raw(u32 n, u32 a, u32 b, u32 c) {
  __asm__ volatile("int $0x80"
                   : "+a"(n)
                   : "b"(a), "c"(b), "d"(c)
                   : "memory", "cc");
  return n;
}
static inline int api(u32 n, u32 a, u32 b, u32 c) {
  return (int)api_raw(n, a, b, c);
}
/* Console device access belongs exclusively to the kernel-started conhost. */
static inline int ConsoleReadKey(void) { return api(SYS_CONSOLE, 0, 0, 0); }
static inline int ConsolePresent(const ConsoleFrame* frame) {
  return api(SYS_CONSOLE, 1, (u32)frame, sizeof(*frame));
}
static inline int ConsoleWait(const ConsoleWaitRequest* request) {
  return api(SYS_CONSOLE, (u32)ConsoleOp::Wait, (u32)request, sizeof(*request));
}
static inline int api_wait(u32 call, int handle, const void* buffer, u32 selector, u32 timeout) {
  __asm__ volatile("int $0x80" : "+a"(call)
                   : "b"(handle), "c"(buffer), "d"(selector), "S"(timeout)
                   : "memory", "cc");
  return (int)call;
}
static inline void Exit(int n) {
  api(SYS_EXIT, (u32)n, 0, 0);
  for (;;) {
  }
}
static inline int ReadKernelLog(void* out,u32 capacity) {
  return api(SYS_KLOG_READ,(u32)out,capacity,0);
}
static inline void Yield(u32 ticks) {
  api(SYS_YIELD, ticks, 0, 0);
}
/* Query output is unchanged on failure; older kernels return S_INVALID. */
static inline int QuerySystemInfo(SystemInfo *out) {
  return api(SYS_SYSTEM_INFO, (u32)out, sizeof(*out), 0);
}
static inline int QuerySystemSnapshot(SystemSnapshot *out) {
  return api(SYS_SYSTEM_SNAPSHOT, (u32)out, sizeof(*out), 0);
}
static inline int QueryStartInfo(StartInfo *out) {
  return api(SYS_START_INFO, (u32)out, sizeof(*out), 0);
}
static inline int QueryReclaimScore(i32* out) {
  return api(SYS_RECLAIM_SCORE, (u32)ReclaimScoreOp::Query, (u32)out, 0);
}
static inline int SetReclaimScore(i32 priority) {
  return api(SYS_RECLAIM_SCORE, (u32)ReclaimScoreOp::Set, (u32)priority, 0);
}
static inline int AnonSetPurgeable(void* base, bool enabled) {
  return api(SYS_ANON_PURGEABLE, (u32)base, (u32)(enabled ? AnonPurgeableOp::Mark : AnonPurgeableOp::Clear), 0);
}
static inline int AnonQuery(const void* base) {
  return api(SYS_ANON_PURGEABLE, (u32)base, (u32)AnonPurgeableOp::Query, 0);
}
static inline int AnonLock(void* base) { return api(SYS_ANON_LOCK, (u32)base, 0, 0); }
static inline int AnonUnlock(void* base) { return api(SYS_ANON_UNLOCK, (u32)base, 0, 0); }
/* Map returns a raw EAX value. Decode it before using it as an address. */
static inline u32 AnonMap(u32 bytes) {
  return api_raw(SYS_ANON_MAP, bytes, 0, 0);
}
static constexpr int AnonMapStatus(u32 result) {
  /* Only the complement of a reserved error is converted to a signed value. */
  return result >= ANON_MAP_ERROR_BASE ? -1 - (int)(~result) : S_OK;
}
static inline int AnonUnmap(void *base) {
  return api(SYS_ANON_UNMAP, (u32)base, 0, 0);
}
static inline int AnonUnmapRange(void *base, u32 bytes) {
  return api(SYS_ANON_UNMAP_RANGE, (u32)base, bytes, 0);
}
static inline int CreateProcess(const ProcessCreateSpec* spec, u32* pid) {
  return api(SYS_PROCESS_CREATE, (u32)spec, spec ? spec->size : 0, (u32)pid);
}
// Raw CreateProcess retains the explicit-grant ABI. Ordinary applications
// use this entry for child processes sharing their directory snapshot.
static inline int CreateChild(const ProcessCreateSpec* input, u32* pid) {
  if (!input || input->size != sizeof(*input)) return S_INVALID;
  SystemInfo info{};
  int status = QuerySystemInfo(&info);
  if (status < 0) return status;
  if (!(info.features & FEATURE_PROCESS_FS)) return S_NOTSUPPORTED;
  ProcessCreateSpec spec = *input;
  spec.startup_flags |= INHERIT_FS;
  return CreateProcess(&spec, pid);
}
static inline int Chdir(const char* path) { return api(SYS_CHDIR, (u32)path, 0, 0); }
static inline int GetCwd(char* path, u32 capacity) { return api(SYS_GETCWD, (u32)path, capacity, 0); }
static inline int ManageProcess(u32 pid) { return api(SYS_PROCESS_MANAGE, pid, (u32)ProcessManageOp::Cancel, 0); }
static inline int CancelJob(u32 group) {
  return api(SYS_PROCESS_MANAGE, group, (u32)ProcessManageOp::CancelJob, 0);
}
static inline int TakeShellInterrupt() {
  return api(SYS_PROCESS_MANAGE, 0, (u32)ProcessManageOp::TakeInterrupt, 0);
}
static inline int ContinueJob(u32 leader, u32 flags) {
  return api(SYS_PROCESS_MANAGE, leader, (u32)ProcessManageOp::Continue, flags);
}
// A zero WAIT handle selects any retained child or job. A stop is consumed once.
static inline int PollJob(ProcessCompletion* out) {
  return api(SYS_PROCESS_RESULT, 0, (u32)out, RESULT_JOB_FLAG);
}
static inline int WaitJob(int leader, ProcessCompletion* out, u32 timeout) {
  return api_wait(SYS_PROCESS_RESULT, leader, out, RESULT_BLOCK_FLAG | RESULT_JOB_FLAG, timeout);
}
static inline int ListProcesses(ProcessList* list) { return api(SYS_PROCESS_LIST, (u32)list, sizeof(*list), 0); }
static inline int ProcessDetails(u32 pid, ProcessInfoV2* info) { return api(SYS_PROCESS_INFO, pid, (u32)info, info->size); }
/* Completion handles grant WAIT only; cancellation uses an authorized full PID. */
static inline int GetProcessResult(int handle, ProcessCompletion *out) {
  return api(SYS_PROCESS_RESULT, (u32)handle, (u32)out, sizeof(*out));
}
/* Explicit blocking calls use zero for an indefinite wait. */
static inline int WaitProcess(int handle, ProcessCompletion* out, u32 timeout) {
  return api_wait(SYS_PROCESS_RESULT, handle, out, RESULT_BLOCK_FLAG, timeout);
}
static inline int PipeCreate(u32 capacity, PipePair *out) {
  return api(SYS_PIPE_CREATE, capacity, (u32)out, sizeof(*out));
}
static inline int FileStream(int file, u32 mode) {
  return api(SYS_FILE_STREAM, file, mode, 0);
}
static inline int QueryStreamInfo(int stream, StreamInfo* out) {
  return api(SYS_STREAM_INFO, stream, (u32)out, sizeof(StreamInfo));
}
static inline int StreamReady(int handle) {
  return api(SYS_STREAM_READY, (u32)handle, 0, 0);
}
static inline int QueryPipeLimits(PipeLimits *out) {
  return api(SYS_PIPE_LIMITS, (u32)out, sizeof(*out), 0);
}
static inline int TerminalCall(u32 op,int handle,void* buffer,u32 bytes,u32 value,u32 extra) {
  TerminalRequest r={op,(u32)handle,(u32)buffer,bytes,value,extra};
  return api(SYS_TERMINAL,(u32)&r,sizeof(r),0);
}
static inline int TerminalEditSend(int t, const TerminalEdit* edit) {
  if(!edit){return S_INVALID;}
  TerminalEdit snapshot=*edit;snapshot.size=sizeof(snapshot);snapshot.version=3;
  return TerminalCall(TERM_EDIT,t,&snapshot,sizeof(snapshot),0,TERM_EDIT_BLOCK);
}
static inline int TerminalEditWait(int t) {
  return TerminalCall(TERM_EDIT_STATUS, t, 0, 0, 0, TERM_EDIT_BLOCK);
}
static inline int TerminalCreate(u32 w,u32 h){return TerminalCall(TERM_CREATE,0,0,0,w,h);}
static inline int TerminalCurrent(void){return TerminalCall(TERM_CURRENT,0,0,0,0,0);}
static inline int TerminalGetInfo(int t,TerminalInfo* out){return TerminalCall(TERM_INFO,t,out,sizeof(*out),0,0);}
static inline int TerminalMode(int t,u32 flags){return TerminalCall(TERM_MODE,t,0,0,flags,0);}
static inline int TerminalRead(int t,void* b,u32 n){return TerminalCall(TERM_READ,t,b,n,0,0);}
static inline int TerminalReadBlocking(int t, void* out, u32 bytes, u32 timeout) {
  return TerminalCall(TERM_READ, t, out, bytes, TERM_READ_BLOCK, timeout);
}
static inline int TerminalWaitInput(int t, u32 timeout, u32 flags=0) {
  return TerminalCall(TERM_WAIT_INPUT, t, 0, 0, flags, timeout);
}
static inline int TerminalWrite(int t,const void* b,u32 n){return TerminalCall(TERM_WRITE,t,(void*)b,n,0,0);}
static inline int TerminalDrain(int t,void* b,u32 n){return TerminalCall(TERM_DRAIN,t,b,n,0,0);}
static inline int TerminalNextEvent(int t,TerminalEvent* e){return TerminalCall(TERM_EVENT,t,e,sizeof(*e),0,0);}
static inline int TerminalFeed(int t,u32 type,const void* b,u32 n,u32 value){return TerminalCall(TERM_FEED,t,(void*)b,n,type,value);}
/* Compatibility launchers acquire grants; strict children use only handed-in
   directory handles. Close/Dup retain their existing ownership rules. */
static inline int GrantDirectory(const char *path, u32 rights) {
  return api(SYS_DIR_GRANT, (u32)path, rights, 0);
}
static inline int WorkspaceDirectory(void){return api(SYS_WORKSPACE,0,0,0);}
static inline int StartDirectory(void) {
  return api(SYS_START_DIRECTORY, 0, 0, 0);
}
static inline int OpenAt(int directory, const char *path, u32 rights, u32 flags) {
  OpenRequest request = {(u32)path, rights, flags};
  return api(SYS_OPEN_AT, (u32)directory, (u32)&request, sizeof(request));
}
static inline int RemoveAt(int directory, const char *path, int is_directory) {
  return api(SYS_REMOVE_AT, (u32)directory, (u32)path, (u32)is_directory);
}
static inline int RenameAt(int source_dir, const char *source, int target_dir, const char *target) {
  RenameSpec spec = {(u32)source_dir, (u32)source, (u32)target_dir, (u32)target};
  return api(SYS_RENAME_AT, (u32)&spec, sizeof(spec), 0);
}
/* Fixed-size argument block used by legacy launchers. */
static inline int QueryCliInfo(CliInfo *out) {
  return api(SYS_CLI_INFO, (u32)out, sizeof(*out), 0);
}
static inline int StreamRead(int handle, void *out, u32 capacity) {
  if (capacity & STREAM_BLOCK_FLAG) return S_INVALID;
  return api(SYS_STREAM_READ, (u32)handle, (u32)out, capacity);
}
static inline int StreamWrite(int handle, const void *data, u32 bytes) {
  if (bytes & STREAM_BLOCK_FLAG) return S_INVALID;
  return api(SYS_STREAM_WRITE, (u32)handle, (u32)data, bytes);
}
/* File I/O is synchronous. Pipe and terminal waits accept a deadline. */
static inline int StreamReadBlocking(int handle, void* out, u32 bytes, u32 timeout) {
  if (bytes > STREAM_IO_MAX) return S_INVALID;
  return api_wait(SYS_STREAM_READ, handle, out, STREAM_BLOCK_FLAG | bytes, timeout);
}
static inline int StreamWriteBlocking(int handle, const void* data, u32 bytes, u32 timeout) {
  if (bytes > STREAM_IO_MAX) return S_INVALID;
  return api_wait(SYS_STREAM_WRITE, handle, data, STREAM_BLOCK_FLAG | bytes, timeout);
}
/* The caller owns info/argv storage; pointers remain valid while info does. */
static inline int CliArguments(CliInfo *info, char **argv, u32 capacity) {
  if (!info || !argv) return S_INVALID;
  int result = QueryCliInfo(info);
  if (result < 0) return result;
  if (info->size != sizeof(*info) || info->version != CLI_INFO_VERSION || info->argc > RUN_ARGC ||
      info->argv_bytes > RUN_ARGS) return S_INVALID;
  if (capacity <= info->argc) return S_LIMIT;
  for (u32 i = 0; i < info->argc; i++) {
    if (info->offsets[i] >= info->argv_bytes) return S_INVALID;
    argv[i] = info->bytes + info->offsets[i];
  }
  argv[info->argc] = 0;
  return (int)info->argc;
}
// Keep the CLI byte-count convention while sharing blocking writes.
static inline int StreamWriteAll(int handle, const void* data, u32 bytes) {
  const u8* p = (const u8*)data;
  while (bytes) {
    u32 chunk = bytes > STREAM_IO_MAX ? STREAM_IO_MAX : bytes;
    int n = StreamWrite(handle,p,chunk);
    if (n==S_AGAIN) n=StreamWriteBlocking(handle,p,chunk,0);
    if (n<=0) return n ? n : S_IO;
    p+=n; bytes-=n;
  }
  return S_OK;
}
static inline int CliWriteAll(int handle, const void* data, u32 bytes) {
  if (!bytes) return StreamWrite(handle,data,0);
  int rc=StreamWriteAll(handle,data,bytes);
  return rc<0 ? rc : (int)bytes;
}
static inline const char *Arguments(void) {
  return (const char *)USER_ARGUMENTS;
}
static inline int Calendar(CalendarTime *value) {
  return api(SYS_CALENDAR, (u32)value, sizeof(*value), 0);
}
static inline int Time(TimeOfDay *value) {
  return api(SYS_TIME, (u32)value, sizeof(*value), 0);
}
static inline int Close(int h) {
  return api(SYS_CLOSE, (u32)h, 0, 0);
}
void copy(char *, const char *);
void Log(const char *);
__attribute__((cdecl,noreturn)) void pavonis_thread_start(int (*entry)(void*), void* argument);
#ifdef __cplusplus
}
namespace pavonis {
namespace file_v2 {
struct NativeTransport {
  u32 address(const void* pointer, u32) { return (u32)pointer; }
  int call(u32 syscall, u32 a, u32 b, u32 c) { return api(syscall, a, b, c); }
};
}
static inline int mprotect(void* base, u32 bytes, MemoryProtection protection) {
  return api(SYS_MPROTECT, (u32)base, bytes, (u32)protection);
}
}

static inline int OpenAtV2(int directory, const char* path, u32 rights, u32 flags = 0) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).open(directory, path, rights, flags);
}
static inline int FileReadAtV2(int file, u64 offset, void* buffer, u32 bytes) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).read(file, offset, buffer, bytes);
}
static inline int FileWriteAtV2(int file, u64 offset, const void* buffer, u32 bytes, u32 flags = 0) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).write(file, offset, buffer, bytes, flags);
}
static inline int FileAppendV2(int file, const void* buffer, u32 bytes) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).append(file, buffer, bytes);
}
static inline int FileGetStatV2(int file, FileStatV2* output) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).stat(file, output);
}
static inline int DirectoryReadV2(int directory, DirPageV2* page) {
  if (!page) { return S_INVALID; }
  pavonis::file_v2::NativeTransport transport;
  return pavonis::file_v2::Client(transport).directory(directory, *page, (void*)page->buffer, page->capacity);
}
static inline int FileStageV2(int directory, const char* path, int expected_file, u64 expected_change, u32 flags = 0) {
  pavonis::file_v2::NativeTransport transport;
  return pavonis::file_v2::Client(transport).stage(directory, path, expected_file, expected_change, flags);
}
static inline int FilePublishV2(int stage, CommitInfoV2* output) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).publish(stage, output);
}
static inline int FileCommitV2(int stage, CommitInfoV2* output) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).commit(stage, output);
}
static inline int DirectoryCommitV2(int directory, CommitInfoV2* output) {
  pavonis::file_v2::NativeTransport transport; return pavonis::file_v2::Client(transport).commit_directory(directory, output);
}

static inline int Open(const char* path, u32 rights, u32 flags = 0) {
  return OpenAtV2(FS_AT_CWD, path, rights, flags);
}
static inline int Remove(const char* path, bool directory = false) {
  return RemoveAt(FS_AT_CWD, path, directory);
}
static inline int Rename(const char* from, const char* to) {
  return RenameAt(FS_AT_CWD, from, FS_AT_CWD, to);
}
static inline int CommitWorkspace(CommitInfoV2* result) {
  int home = Open("/home/user", FS_LOOKUP | FS_COMMIT, OPEN_DIRECTORY);
  if (home < 0) return home;
  int status = DirectoryCommitV2(home, result);
  Close(home);
  return status;
}

namespace pavonis::event {
inline int create() { return api(SYS_EVENT_CREATE, 0, 0, 0); }
inline int set(int handle, bool signaled) {
  return api(SYS_EVENT_SET, (u32)handle, signaled ? 1u : 0u, 0);
}
// 保持旧查询语义；未置位为 S_AGAIN，不挂起线程。
inline int query(int handle) { return api(SYS_EVENT_WAIT, (u32)handle, 0, 0); }
// 手动复位事件；零为无限等待，有限等待最多 STREAM_WAIT_MAX 个 tick。
inline int wait(int handle, u32 timeout = 0) {
  return api(SYS_EVENT_WAIT_BLOCK, (u32)handle, timeout, 0);
}
inline bool available() {
  SystemInfo info;
  return QuerySystemInfo(&info) == S_OK && (info.features & FEATURE_EVENT_WAIT) != 0;
}
}
namespace pavonis::thread {
using Entry = int (*)(void*);
inline bool available() {
  SystemInfo info;
  return QuerySystemInfo(&info) == S_OK && (info.features & FEATURE_THREAD_JOIN) != 0;
}
inline int create(Entry entry, void* argument = nullptr,
                  ThreadCreateFlags flags = ThreadCreateFlags::Joinable, u32 stackBytes = 16384) {
  ThreadCreateSpec spec{sizeof(spec), 2, (u32)entry, (u32)argument,
                        (u32)pavonis_thread_start, (u32)flags, stackBytes};
  return api(SYS_THREAD_CREATE, (u32)&spec, sizeof(spec), 0);
}
inline int query(int tid, ThreadResult* out) {
  return api(SYS_THREAD_JOIN, (u32)tid, (u32)out, sizeof(*out));
}
inline int join(int tid, ThreadResult* out, u32 timeout = 0) {
  return api_wait(SYS_THREAD_JOIN, tid, out, THREAD_JOIN_BLOCK_FLAG, timeout);
}
inline int detach(int tid) { return api(SYS_THREAD_DETACH, (u32)tid, 0, 0); }
[[noreturn]] inline void exit(int code) {
  api(SYS_THREAD_EXIT_CODE, (u32)code, 0, 0);
  Exit(S_INVALID); // 错误内核若意外返回，终止进程，禁止返回伪栈帧。
  for (;;) {}
}
}
#endif
#endif
