#ifndef SINO_TEST_SESSION_CREATE_H
#define SINO_TEST_SESSION_CREATE_H
#include "../../user/interactive.h"
static int TestSessionStart(int control, const InteractiveSpec* request, int directory, int role, const char* testImage = nullptr) {
  const char* path = request->program == IX_SHELL ? "gsh.snx" : request->program == IX_COMMAND ? "gcmd.snx" :
    request->program == IX_READTOOLS || request->program == IX_BOOTTOOLS ? "tview.snx" :
    request->program == IX_WRITETOOLS || request->program == IX_BOOTCOPY ? "writer.snx" : "brokerqa.snx";
#ifdef SINO_EXT2_CANDIDATE
  if(request->program==IX_READTOOLS||request->program==IX_BOOTTOOLS||request->program==IX_WRITETOOLS||request->program==IX_BOOTCOPY){path="gcmd.snx";}
#endif
  if(testImage){path=testImage;}
  ProcessCreateSpec spec{}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
  spec.image_directory = StartBootDirectory(); spec.path = (u32)path;
  spec.control = control; spec.request_id = role ? request->id : 0;
  #ifdef SINO_EXT2_CANDIDATE
  if(request->program==IX_SHELL){spec.boot_directory=StartBootDirectory();spec.boot_rights=FS_READ|FS_LOOKUP|FS_ENUM;}
#endif
  if(request->program==IX_BOOTCOPY){spec.boot_directory=StartBootDirectory();spec.boot_rights=FS_READ|FS_LOOKUP;}
  spec.directory = directory; spec.directory_rights = request->rights;
  if (!role) { spec.argc = request->argc; spec.argv_bytes = request->bytes; spec.argv = (u32)request->argv; spec.offsets = (u32)request->offsets; }
  u32 pid = 0; return CreateProcess(&spec, &pid);
}
static int TestSessionRequest(int control, InteractiveSpec* request) {
  InteractiveRequestInfo info{};
  int result = InteractiveRequest(control, &info);
  if (!result) { memset(request, 0, sizeof(*request)); request->size = sizeof(*request); request->version = 1;
    request->program = info.program; request->id = info.id; request->rights = info.rights; }
  return result;
}
#endif
