#include "kernel.h"
#include "klog.h"
#include "serial_log.h"
#include "lib/kstring.h"
#include "sync/irq.h"

namespace {
u8 ring[KLOG_CAPACITY];
u32 cursor, retained;
}

void klog_write_bytes(const void* data, u32 length) {
  const u8* p = (const u8*)data;
  while (length) {
    const u32 count=length>128?128:length;
    {
      sync::IrqGuard guard;
      for (u32 i=0;i<count;++i) {
        ring[cursor]=p[i];
        cursor=(cursor+1)%KLOG_CAPACITY;
      }
      retained+=count;
      if (retained>KLOG_CAPACITY) retained=KLOG_CAPACITY;
    }
    for (u32 i=0;i<count;++i) outb(0xe9,p[i]);
    serial_log::write(p,count);
    p+=count;
    length-=count;
  }
}

// The syscall prepares every destination page before taking this snapshot.
u32 klog_read(void* out, u32 capacity) {
  sync::IrqGuard guard;
  const u32 count=capacity<retained?capacity:retained;
  const u32 start=(cursor+KLOG_CAPACITY-count)%KLOG_CAPACITY;
  const u32 first=count>KLOG_CAPACITY-start?KLOG_CAPACITY-start:count;
  memcpy(out,ring+start,first);
  if (count>first) memcpy((u8*)out+first,ring,count-first);
  return count;
}
void pr_debug(const char* s) {
  klog_write_bytes(s, strlen(s));
}
static void hex(char* text, u32 v) {
  const char* h = "0123456789ABCDEF";
  text[0]='0'; text[1]='x';
  for (int i=0;i<8;++i) text[i+2]=h[(v>>(28-4*i))&15];
}
void pr_debug_hex(u32 v) {
  char text[10];
  hex(text,v);
  klog_write_bytes(text,sizeof(text));
}

#if PAVONIS_DEBUG_LOG
static const char* volatile phase = "entry";
void klog_set_phase(const char* literal) { phase=literal; }
#endif

void klog_incident(const char* prefix,u32 value) {
  // Fit one ring write even on the exception stack. Never wait for a clock.
  char line[128];
  u32 n=0;
  while (*prefix && n<sizeof(line)-11) line[n++]=*prefix++;
  hex(line+n,value);
  n+=10;
#if PAVONIS_DEBUG_LOG
  const char* p=phase;
  const char suffix[]=" phase=";
  if (n+sizeof(suffix)<sizeof(line)) {
    memcpy(line+n,suffix,sizeof(suffix)-1);
    n+=sizeof(suffix)-1;
    while (*p && n<sizeof(line)-1) line[n++]=*p++;
  }
#endif
  line[n++]='\n';
  klog_write_bytes(line,n);
}
