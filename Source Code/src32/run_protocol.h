#ifndef PAVONIS_RUN_PROTOCOL_H
#define PAVONIS_RUN_PROTOCOL_H
#include "api.h"
// Private SCS2 run protocol. Version 2 drains live stdout/stderr pipes.
typedef struct {
  u32 size, version, flags, path, argc, argv_bytes, argv, offsets;
  u32 input_bytes, input, timeout_ticks, reserved;
} RunSpec;
typedef struct {
  u32 size, version, runs, argc, argv_bytes, input_bytes;
  u32 io_bytes, timeout_ticks;
} RunLimits;
typedef struct {
  ProcessCompletion completion;
  u32 input_bytes, incomplete;
  u64 out_bytes, err_bytes;
} RunResult;
static_assert(sizeof(RunResult)==96 && sizeof(RunLimits)==32, "SCS2 run layout");
#endif
