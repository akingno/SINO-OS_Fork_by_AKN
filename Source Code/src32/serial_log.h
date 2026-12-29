#pragma once
#include "types.h"

#if SINO_SERIAL_LOG && defined(SINO_SHELL_BRIDGE)
#error COM1 cannot carry raw diagnostics and ShellBridge frames together
#endif

namespace serial_log {
#if SINO_SERIAL_LOG
#if SINO_REMOTE
void interrupt();
int receive(u8*,u32);
int transmit(const u8*,u32);
#endif
void init();
void queueMode();
#if SINO_HP
void finish();
#endif
void write(const u8*,u32);
void poll();
void emergency();
#else
inline void init() {}
inline void queueMode() {}
inline void write(const u8*,u32) {}
inline void poll() {}
inline void emergency() {}
#endif
}
