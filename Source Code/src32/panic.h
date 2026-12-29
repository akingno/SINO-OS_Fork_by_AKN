#ifndef PAVONIS_PANIC_H
#define PAVONIS_PANIC_H
#include "kernel.h"
#ifdef __cplusplus
extern "C" {
#endif

void panic_exception(const Frame*, u32, u32);
void panic(const char*, u32, u32);

#ifdef __cplusplus
}
#endif
#endif
