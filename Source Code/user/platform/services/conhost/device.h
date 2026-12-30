#pragma once
#include "../../include/sdk.h"

// Only the kernel-started console host has device access.
static inline int ConsoleReadKey() { return api(SYS_CONSOLE, 0, 0, 0); }
static inline int ConsoleQuery(ConsoleView& view) {
  return api(SYS_CONSOLE,(u32)ConsoleOp::View,(u32)&view,sizeof(view));
}
static inline int ConsoleBind(ConsoleView& view) {
  return api(SYS_CONSOLE,(u32)ConsoleOp::Bind,(u32)&view,sizeof(view));
}
static inline int ConsoleSubmit(const ConsoleRegion& region) {
  return api(SYS_CONSOLE,(u32)ConsoleOp::Region,(u32)&region,sizeof(region));
}
static inline int ConsoleWait(const ConsoleWaitRequest* request) {
  return api(SYS_CONSOLE, (u32)ConsoleOp::Wait, (u32)request, sizeof(*request));
}
