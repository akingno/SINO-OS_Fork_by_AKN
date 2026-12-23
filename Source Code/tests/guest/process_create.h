#ifndef SINO_TEST_PROCESS_CREATE_H
#define SINO_TEST_PROCESS_CREATE_H
#include "../../user/stream.h"
#include "../../src32/run_capture.h" // Private test adapter only.
// Test scaffolding uses explicit image/child grants; no ambient process syscall.
struct TestChildIdentity { int handle; u32 pid; };
static TestChildIdentity test_children[64];
static int TestRemember(int handle, u32 pid) {
  if (handle < 0) { return handle; }
  for (auto& item : test_children) {
    if (!item.handle || GetProcessResult(item.handle, nullptr) == S_BADHANDLE) { item = {handle, pid}; return handle; }
  }
  return handle;
}
static int TestCancel(int handle) {
  ProcessCompletion done;
  const int status = GetProcessResult(handle, &done);
  if (status == S_OK) { return S_OK; }
  if (status == S_BADHANDLE) { return S_BADHANDLE; }
  for (const auto& item : test_children) { if (item.handle == handle) { return ManageProcess(item.pid); } }
  return S_BADHANDLE;
}
static int TestCreate(const char* path, u32 argc, u32 bytes, const void* args, const u32* offsets,
    u32 directory = 0, u32 rights = 0, u32 in = 0, u32 out = 0, u32 err = 0, bool delegateImages = true, u32 control = 0, u32 request = 0) {
  if (!path || path[0] != '/' || path[1] != 'b' || path[2] != 'o' || path[3] != 'o' || path[4] != 't' || path[5] != '/') { return S_INVALID; }
  const int images = StartBootDirectory();
  if (images < 0) { return images; }
  ProcessCreateSpec spec{}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
  spec.image_directory = images; spec.path = (u32)(path + 6);
  spec.argc = argc; spec.argv_bytes = bytes; spec.argv = (u32)args; spec.offsets = (u32)offsets;
  spec.control = control; spec.request_id = request;
  spec.directory = directory; spec.directory_rights = rights; spec.in = in; spec.out = out; spec.err = err;
  if (delegateImages) { spec.boot_directory = images; spec.boot_rights = FS_READ | FS_LOOKUP | FS_ENUM | FS_EXECUTE | FS_DELEGATE; }
  u32 pid = 0; int handle = CreateProcess(&spec, &pid); return TestRemember(handle, pid);
}
static int TestSpawn(const char* path, const char* args, u32 control = 0) {
  u32 offset = 0;
  return TestCreate(path, args && *args ? 1 : 0, args && *args ? strlen(args) + 1 : 0, args, &offset, 0, 0, 0, 0, 0, true, control);
}
static int TestDetached(const char* path, const char* args) {
  int handle = TestSpawn(path, args); if (handle < 0) { return handle; }
  for (const auto& item : test_children) { if (item.handle == handle) { u32 pid = item.pid; Close(handle); return (int)pid; } }
  return S_IO;
}
// Existing fixture builders describe argv and grants with the kernel host-run structures.
// Capture/time limits are deliberately not carried into the user creation ABI.
static int TestStart(const RunSpec* spec, u32 control = 0) {
  return TestCreate((const char*)spec->path, spec->argc, spec->argv_bytes, (const void*)spec->argv, (const u32*)spec->offsets, 0, 0, 0, 0, 0, true, control);
}
#endif
