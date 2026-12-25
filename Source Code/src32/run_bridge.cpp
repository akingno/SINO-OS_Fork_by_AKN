/* Development-only v2 protocol; owns only tasks created by this session. */
#include "run_bridge.h"
#include "work.h"
#ifdef SINO_SHELL_BRIDGE
#include "task/task.h"
#include "task/kernel_wait.h"
#include "klog.h"
#include "filesys.h"
#include "lib/kstring.h"
static Handle owner[HANDLES];
static u32 nonce[2], last_id, lease;
static int active;
static constexpr u32 ReadRootRights = FS_READ | FS_LOOKUP | FS_ENUM | FS_DELEGATE;
static bool root_pending;
static u32 root_nonce[2], root_mode, roots[2], boot_directory;
static int root_status[2] = {S_AGAIN, S_AGAIN};
// SCS2 framing stays on the main loop. Only this kernel worker reads the root.
// A private handle table pins an in-flight result across session expiry/replacement.
static void run_bridge_root_thread() {
    const u32 saved[2] = {root_nonce[0], root_nonce[1]}, mode = root_mode;
    const u32 rights = mode ? FS_WORKSPACE_RIGHTS : ReadRootRights;
    Handle temporary[HANDLES]{};
    int handle = filesys_root_directory(temporary, "/", rights);
    if (active && nonce[0] == saved[0] && nonce[1] == saved[1]) {
      int result = handle;
      if (handle >= 0) {
        Object* object = handle_get(temporary, handle, ObjType::DIRECTORY, 0);
        result = handle_open(owner, (int)(object - objects), rights);
        if (result >= 0) { ++object->refs; roots[mode] = (u32)result; }
      }
      root_status[mode] = result < 0 ? result : S_OK;
    }
    handles_close(temporary); root_pending = false;
}
[[maybe_unused]] static int root_directory(u32 rights) {
  if (!rights || (rights & ~FS_WORKSPACE_RIGHTS)) { return S_INVALID; }
  u32 mode = (rights & ~ReadRootRights) ? 1u : 0u;
  if (roots[mode]) { return (int)roots[mode]; }
  if (root_status[mode] != S_AGAIN) { return root_status[mode]; }
  if (!root_pending) {
    root_nonce[0] = nonce[0]; root_nonce[1] = nonce[1]; root_mode = mode;
    root_pending = true;
    int result = task::startKernel(run_bridge_root_thread);
    if (result < 0) { root_pending = false; return result; }
  }
  return S_AGAIN;
}
#ifdef SINO_EXT2_CANDIDATE
// Payload and handles belong to the worker until its final publication. Session
// replacement can close owner but cannot invalidate this private launch table.
static u8 launch_body[208+RUN_ARGS+RUN_BYTES];
static u32 launch_size,launch_rights,launch_nonce[2];
static u32 launch_state; // 0 idle, 1 executing, 2 result awaiting the identical retry
static int launch_status;
static void run_bridge_launch_thread() {
  Handle temporary[HANDLES]{};
  const u32* header=(const u32*)launch_body;
  RunSpec spec={sizeof(RunSpec),1,0,(u32)(launch_body+16),header[1],header[2],
    (u32)(launch_body+208),(u32)(launch_body+144),header[3],(u32)(launch_body+208+header[2]),header[0],0};
  int directory=0,boot=0,result=S_OK;
  if(launch_rights){
    directory=filesys_root_directory(temporary,"/",FS_WORKSPACE_RIGHTS);
    if(directory<0){result=directory;}
    if(result==S_OK){boot=filesys_boot_execute(temporary);if(boot<0){result=boot;}}
  }
  if(result==S_OK){result=process_run_start(temporary,&spec,directory>0?(u32)directory:0,launch_rights,
    boot>0?(u32)boot:0,boot>0?FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE:0);}
  bool current=active&&nonce[0]==launch_nonce[0]&&nonce[1]==launch_nonce[1];
  if(current&&result>0){
    Object* object=handle_get(temporary,result,ObjType::PROCESS,0);
    u32 rights=temporary[((u32)result&255)-1].rights;
    int transferred=handle_open(owner,(int)(object-objects),rights);
    if(transferred>0){++object->refs;}else{process_cancel_owned(temporary,result);}
    result=transferred;
  }else if(result>0){process_cancel_owned(temporary,result);}
  handles_close(temporary);
  launch_status=result;launch_state=current?2:0;
}
static int launch_request(const u8* body,u32 bytes,u32 rights) {
  if(launch_state&& (launch_nonce[0]!=nonce[0]||launch_nonce[1]!=nonce[1])){
    if(launch_state==1){return S_AGAIN;}launch_state=0;
  }
  if(launch_state){
    if(bytes!=launch_size||rights!=launch_rights){return S_BUSY;}
    for(u32 i=0;i<bytes;++i){if(body[i]!=launch_body[i]){return S_BUSY;}}
    if(launch_state==1){return S_AGAIN;}
    launch_state=0;return launch_status;
  }
  memcpy(launch_body,body,bytes);launch_size=bytes;launch_rights=rights;
  launch_nonce[0]=nonce[0];launch_nonce[1]=nonce[1];launch_state=1;
  int status=task::startKernel(run_bridge_launch_thread);
  if(status<0){launch_state=0;return status;}return S_AGAIN;
}
#endif
bool runbridge::hasWork(u32 now) {
  return active && (i32)(now - lease) >= 0;
}
static void close_session(void) {
  for (u32 i = 0; i < HANDLES; i++) if (owner[i].generation)
    process_cancel_owned(owner, (owner[i].cookie << 8) | (i + 1));
  handles_close(owner);
  boot_directory = 0; roots[0] = roots[1] = 0; root_status[0] = root_status[1] = S_AGAIN;
  active = 0;
}
void run_bridge_init(void) {
  memset(owner, 0, sizeof(owner)); active = 0;
}
void run_bridge_abort(void) { close_session(); }
void run_bridge_tick(void) {
  if (active && (i32)(ticks - lease) >= 0) {
    close_session();
    pr_debug("RUN BRIDGE lease expired\n");
  }
}
u32 run_bridge_request(const u8* bytes, u32 size, u32 id, u8* out, int* status) {
  *status = S_INVALID;
  if (size < 12) return 0;
  u32 op = *(const u32*)bytes;
  const u32* incoming = (const u32*)(bytes + 4);
  memcpy(out, incoming, 8); /* Echo request identity, including errors. */
  const u8* body = bytes + 12;
  u32 length = size - 12;
  if (op == 1) {
    if (length || id != 1 || !(incoming[0] | incoming[1]) ||
        (incoming[0] == nonce[0] && incoming[1] == nonce[1])) return 8;
    close_session();
    nonce[0] = incoming[0]; nonce[1] = incoming[1];
    last_id = id; active = 1; lease = ticks + RUN_BRIDGE_LEASE;
    RunLimits limits; process_run_limits(&limits); memcpy(out + 8, &limits, sizeof(limits));
    *status = 0; return 8 + sizeof(limits);
  }
  if (!active || incoming[0] != nonce[0] || incoming[1] != nonce[1]) {
    *status = S_DENIED; return 8;
  }
  if (!id || id <= last_id) return 8;
  last_id = id;
  if (op == 2 || op == 8) {
    u32 rights = 0;
    if (op == 8) {
      if (length < 212) { return 8; }
      rights = *(const u32*)body; body += 4; length -= 4;
      if (!rights || (rights & ~FS_WORKSPACE_RIGHTS)) { return 8; }
    }
    if (length < 208) return 8;
    const u32* header = (const u32*)body;
    u32 argc = header[1], argv_bytes = header[2], input_bytes = header[3];
    if (argc > RUN_ARGC || argv_bytes > RUN_ARGS || input_bytes > RUN_BYTES ||
        header[0] > RUN_TIMEOUT_MAX || length != 208 + argv_bytes + input_bytes) return 8;
    const char* path = (const char*)body + 16;
    u32 end = 0; while (end < 128 && path[end]) end++;
    if (end == 128) return 8;
    for (u32 i = end; i < 128; i++) if (path[i]) return 8;
    const u32* offsets = (const u32*)(body + 144);
    for (u32 i = argc; i < RUN_ARGC; i++) if (offsets[i]) return 8;
    u32 argumentEnd=0;
    for(u32 i=0;i<argc;++i){
      if(offsets[i]!=argumentEnd||argumentEnd>=argv_bytes){return 8;}
      while(argumentEnd<argv_bytes&&body[208+argumentEnd]){++argumentEnd;}
      if(argumentEnd==argv_bytes){return 8;}++argumentEnd;
    }
    if(argumentEnd!=argv_bytes){return 8;}
    RunSpec spec = {sizeof(RunSpec), 1, 0, (u32)path, argc, argv_bytes,
        (u32)(body + 208), (u32)offsets, input_bytes,
        (u32)(body + 208 + argv_bytes), header[0], 0};
    int handle;
#ifdef SINO_EXT2_CANDIDATE
    (void)spec;
    lease=ticks+RUN_BRIDGE_LEASE;
    handle=launch_request(body,length,rights);
#else
    if (op == 8) {
      lease = ticks + RUN_BRIDGE_LEASE;
      int directory = root_directory(rights);
      if (directory < 0) { *status = directory; return 8; }
      if (!boot_directory) {
        int boot = filesys_boot_execute(owner);
        if (boot < 0) { *status = boot; return 8; }
        boot_directory = (u32)boot;
      }
      handle = process_run_start(owner, &spec, (u32)directory, rights, boot_directory,
          FS_READ | FS_LOOKUP | FS_ENUM | FS_EXECUTE | FS_DELEGATE);
    } else { handle = process_run_start(owner, &spec, 0, 0, 0, 0); }
#endif
    *status = handle < 0 ? handle : 0;
    if (handle < 0) return 8;
    *(u32*)(out + 8) = (u32)handle; lease = ticks + RUN_BRIDGE_LEASE; return 12;
  }
  if (op == 6 && !length) { lease = ticks + RUN_BRIDGE_LEASE; *status = 0; return 8; }
  if ((op == 3 || op == 4 || op == 5) && length == 4) {
    u32 handle = *(const u32*)body;
    lease = ticks + RUN_BRIDGE_LEASE;
    if (op == 3) {
      RunResult result;
      *status = process_run_result(owner, handle, &result);
      if (*status) return 8;
      memcpy(out + 8, &result, sizeof(result)); return 8 + sizeof(result);
    }
    *status = process_cancel_owned(owner, handle);
    if (op == 5 && !*status) *status = handle_close(owner, handle);
    return 8;
  }
  if (op == 7 && length == 16) {
    const u32* read = (const u32*)body;
    if (read[3] > RUN_BYTES) return 8;
    lease = ticks + RUN_BRIDGE_LEASE;
    int count = process_run_read(owner, read[0], read[1], read[2], out + 8, read[3]);
    *status = count; return count < 0 ? 8 : 8 + (u32)count;
  }
  return 8;
}
#else
bool runbridge::hasWork(u32 now) { (void)now; return false; }
void run_bridge_init(void) {}
void run_bridge_abort(void) {}
void run_bridge_tick(void) {}
u32 run_bridge_request(const u8* bytes, u32 size, u32 id, u8* out, int* status) {
  (void)bytes; (void)size; (void)id; (void)out; *status = -1; return 0;
}
#endif
