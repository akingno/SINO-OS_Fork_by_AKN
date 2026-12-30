#pragma once
#include "../../include/sdk.h"

// Only the kernel-started console host has device access.
static inline int ConsoleReadKey() { return api(SYS_CONSOLE, 0, 0, 0); }
static inline int ConsolePresent(const ConsoleFrame* frame) {
  return api(SYS_CONSOLE, 1, (u32)frame, sizeof(*frame));
}
static inline int ConsoleWait(const ConsoleWaitRequest* request) {
  return api(SYS_CONSOLE, (u32)ConsoleOp::Wait, (u32)request, sizeof(*request));
}
