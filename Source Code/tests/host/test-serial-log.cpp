#include <cassert>
#include <string>
#define PAVONIS_KERNEL_H
#define PAVONIS_SERIAL_LOG 1
#include "../../src32/sync/irq.h"

static std::string sent;
static unsigned reads,depth;
static u8 lsr;
static bool divisor;
static u8 inb(u16 port) {
  assert(!depth);
  ++reads;
  return port==0x3fa ? 0xc0 : lsr;
}
static void outb(u16 port,u8 value) {
  assert(!depth);
  if (port==0x3fb) divisor=(value&0x80)!=0;
  if (port==0x3f8 && !divisor) sent+=char(value);
}
namespace sync {
IrqState saveAndDisable() { return depth++; }
void restore(IrqState d) { depth=d; }
}
#include "../../src32/serial_log.cpp"

int main() {
  using namespace serial_log;
  lsr=0xff;
  init();
  assert(sent.empty());
  lsr=0;
  init();
  assert(sent.empty() && reads<66000);
  lsr=0x60;
  init();
  assert(sent=="KERNEL ENTER\n");
  queueMode();
  sent.clear();
  const std::string block(127,'x');
  const auto record=block+"\n";
  lsr=0;
  for(unsigned n=0;n<33;++n) {
    write((const u8*)record.data(),128);
    poll();
  }
  assert(sent.empty());
  lsr=0x60;
  for(unsigned n=0;n<80;++n) poll();
  assert(sent.find("[WARNING] uart dropped-bytes=0x00000080\n")==4097);
  sent.clear();
  write((const u8*)"later\n",6);
  poll();
  assert(sent=="later\n");
  write((const u8*)"pending",7);
  emergency();
  write((const u8*)"panic",5);
  assert(sent=="later\n\n!PAVONIS EMERGENCY\npanic");
  lsr=0; reads=0;
  for(unsigned n=0;n<100;++n) write((const u8*)"!",1);
  assert(reads<=65536);
}
