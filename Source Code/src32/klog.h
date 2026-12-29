#ifndef PAVONIS_KLOG_H
#define PAVONIS_KLOG_H
#include "types.h"
#ifndef PAVONIS_DEBUG_LOG
#define PAVONIS_DEBUG_LOG 0
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* Always available, including early boot and panic; no automatic newline. */
#define KLOG_CAPACITY 16384u
u32 klog_read(void*, u32);
void klog_write_bytes(const void*, u32);
void pr_debug(const char*);
void pr_debug_hex(u32);
// One short record per incident. Use literal module, event and field names.
void klog_incident(const char* prefix, u32 value);
#define KLOG_WARNING(module,event,field,value) \
  klog_incident("[WARNING] " module " " event " " field "=", (u32)(value))
#define KLOG_ERROR(module,event,field,value) \
  klog_incident("[ERROR] " module " " event " " field "=", (u32)(value))
#define KLOG_PANIC(module,event,field,value) \
  klog_incident("[PANIC] " module " " event " " field "=", (u32)(value))
#if PAVONIS_DEBUG_LOG
void klog_set_phase(const char* literal);
#define KLOG_PHASE(name) klog_set_phase(name)
#else
#define KLOG_PHASE(name) ((void)0)
#endif
#ifdef __cplusplus
}
#endif
#endif
