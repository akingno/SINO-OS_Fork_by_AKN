#ifndef SINO_TEST_SESSION_CREATE_H
#define SINO_TEST_SESSION_CREATE_H
#include "process_create.h"
static int TestSpawnRoot(int control, int directory, u32 rights, const char* image,
                         const char* arg, u32* rootPid=nullptr) {
  ProcessCreateSpec spec{};
  spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
  spec.image_directory=spec.boot_directory=StartBootDirectory();
  spec.boot_rights=FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE;
  spec.path=(u32)image; spec.control=control;
  spec.directory=directory; spec.directory_rights=rights;
  u32 offset=0,pid=0;
  spec.argc=1; spec.argv=(u32)arg; spec.argv_bytes=strlen(arg)+1; spec.offsets=(u32)&offset;
  int handle=CreateProcess(&spec,&pid);
  if (handle>0 && rootPid) *rootPid=pid;
  return handle;
}
#endif
