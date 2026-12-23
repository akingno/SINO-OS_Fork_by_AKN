#ifndef SINO_RUN_CAPTURE_H
#define SINO_RUN_CAPTURE_H
#include "api.h"
// Private development capture protocol; never a Ring 3 SDK execution API.
typedef struct {
  u32 size, version, flags, path, argc, argv_bytes, argv, offsets;
  u32 input_bytes, input, timeout_ticks, reserved;
} RunSpec;
typedef struct { u32 role, offset, buffer, capacity; } RunRead;
typedef struct {
  u32 size, version, runs, argc, argv_bytes, input_bytes, out_bytes, err_bytes;
  u32 io_bytes, timeout_ticks;
} RunLimits;
typedef struct {
  ProcessCompletion completion;
  u32 input_bytes, out_bytes, err_bytes, incomplete;
} RunResult;
#endif
