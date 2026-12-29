#include <stdio.h>
#include <string.h>
#include "../../src32/types.h"
#define PAVONIS_KERNEL_H
/* Use the host libc declarations from <string.h>. */
#define PAVONIS_KSTRING_H
static unsigned char output[128];
static u32 used;
static void outb(u16 port, u8 byte) {
  if (port == 0xe9 && used < sizeof(output))
    output[used++] = byte;
}
#include "../../src32/sync/irq.h"
namespace sync {
IrqState saveAndDisable() { return 0; }
void restore(IrqState) {}
}
#include "../../src32/klog.cpp"
int main(void) {
  const unsigned char bytes[] = {'a', 0, 'b'};
  klog_write_bytes(bytes, 3);
  printf("CHECK\tklog.explicit-length\t%d\n",
         used == 3 && !memcmp(output, bytes, 3));
  used = 0;
  pr_debug_hex(0x12abcdef);
  printf("CHECK\tklog.hex-compatibility\t%d\n",
         used == 10 && !memcmp(output, "0x12ABCDEF", 10));
  used = 0;
  pr_debug("ready");
  const bool raw = used == 5 && !memcmp(output, "ready", 5);
  used = 0;
  int calls=0;
  KLOG_PHASE((++calls,"ps2.init"));
  KLOG_WARNING("ps2","ack-unavailable","command",0xf4);
  const char expected[]="[WARNING] ps2 ack-unavailable command=0x000000F4"
#if PAVONIS_DEBUG_LOG
    " phase=ps2.init"
#endif
    "\n";
  printf("CHECK\tklog.no-prefix-or-newline\t%d\n", raw && calls == PAVONIS_DEBUG_LOG &&
         used == sizeof(expected)-1 && !memcmp(output,expected,used));
  return 0;
}
