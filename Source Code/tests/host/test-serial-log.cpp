#include <cassert>
#include <string>
#define PAVONIS_KERNEL_H
#define PAVONIS_SERIAL_LOG 1
#define PAVONIS_REMOTE 1
#include "../../src32/sync/irq.h"

static std::string captured;
static unsigned reads,depth;
static u8 lsr;
static bool divisor,inject,pending,irqTest;
static volatile u32 ticks;
static u8 inb(u16 port) {
  if (port==0x3fa) { return pending ? 0xc4 : 0xc1; }
  if (port==0x3f8) { pending=false; return 'z'; }
  assert(!depth || irqTest);
  ++reads;
  if (pending && port==0x3fd) { return lsr|1; }
  return port==0x3fa ? 0xc0 : lsr;
}
static void outb(u16 port,u8 value) {
  assert(!depth || irqTest);
  if (inject && port==0x3f9) { pending=true; inject=false; }
  if (port==0x3fb) divisor=(value&0x80)!=0;
  if (port==0x3f8 && !divisor) captured+=char(value);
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
  assert(captured.empty());
  lsr=0;
  init();
  assert(captured.empty() && reads<66000);
  lsr=0x60;
  init();
  assert(captured=="KERNEL ENTER\n");
  queueMode();
  captured.clear();
  const std::string block(127,'x');
  const auto record=block+"\n";
  lsr=0;
  for(unsigned n=0;n<33;++n) {
    write((const u8*)record.data(),128);
    poll();
  }
  assert(captured.empty());
  lsr=0x60;
  for(unsigned n=0;n<80;++n) poll();
  assert(captured.find("[WARNING] uart dropped-bytes=0x00000080\n")==4097);
  captured.clear();
  write((const u8*)"later\n",6);
  poll();
  assert(captured=="later\n");
  write((const u8*)"pending",7);
  emergency();
  write((const u8*)"panic",5);
  assert(captured=="later\n\n!PAVONIS EMERGENCY\npanic");
  lsr=0; reads=0;
  for(unsigned n=0;n<100;++n) write((const u8*)"!",1);
  assert(reads<=65536);

  // A second byte arrives during kick(), without a second IRQ edge.
  // The preceding panic deliberately left the pre-panic log queued.
  assert(size==7);
  head=size=0;
  irqTest=true;
  mode=Mode::Queued;
  lsr=0x60;
  pending=inject=true;
  interrupt();
  u8 pair[2]={};
  assert(!pending && receive(pair,2)==2 && pair[0]=='z' && pair[1]=='z');
  lsr=0;
  assert(transmit(pair,2)==2);
  assert(transmit(pair,2)==0);
  write(pair,2);
  lsr=0x60;
  pending=true;
  poll();
  assert(size==2 && sent==queued);
  assert(transmit(pair,2)==2);
  poll();
  assert(!size);
  // An abandoned reply cannot suppress logs indefinitely, even at wrap.
  ticks=0xfffffffeu;
  assert(transmit(pair,2)==0);
  write(pair,2);
  for(unsigned i=0;i<8;i++) { pending=true; poll(); }
  assert(size==2);
  ticks=3;
  poll();
  assert(!size && !depth);
}
