#include "kernel.h"
#include "klog.h"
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
void pr_debug_hex(u32 v) {
  const char* h = "0123456789ABCDEF";
  char text[10]={'0','x'};
  for (int i=0;i<8;++i) text[i+2]=h[(v>>(28-4*i))&15];
  klog_write_bytes(text,sizeof(text));
}
