#include "serial_log.h"
#if PAVONIS_SERIAL_LOG
#include "uart.h"
#if PAVONIS_REMOTE
#include "remote_wire.h"
#endif
#include "sync/irq.h"

namespace serial_log {
namespace {
enum class Mode { Off, Early, Queued, Panic };
Mode mode;
constexpr u32 capacity=4096;
u8 buffer[capacity];
u32 head, size, lost, budget;
u32 burst;
bool dropping;

// No clock or scheduler required. One timeout disables this output only.
void direct(const u8* data,u32 length) {
  while (length--) {
    u32 spins=65536;
    for (;;) {
      if (!budget || !spins--) { mode=Mode::Off; return; }
      --budget;
      const u8 status=uart::status();
      if (status==0xff) { mode=Mode::Off; return; }
      if (status&0x20) break;
    }
    uart::send(*data++);
  }
}
void append(u8 byte) {
  buffer[(head+size)%capacity]=byte;
  ++size;
}
void reportLoss() {
  char notice[]="\n[WARNING] uart dropped-bytes=0x00000000\n";
  if (!lost || capacity-size<sizeof(notice)-1) return;
  for (u32 i=0;i<8;++i)
    notice[sizeof(notice)-3-i]="0123456789ABCDEF"[(lost>>(4*i))&15];
  for (u32 i=0;i<sizeof(notice)-1;++i) append(notice[i]);
  lost=0;
}
}

#if PAVONIS_REMOTE
#include "remote_uart.inc"
#endif
void init() {
  if (uart::status()==0xff) return;
  uart::init(false);
  burst=(inb(uart::base+2)&0xc0)==0xc0 ? 16 : 1;
  mode=Mode::Early;
  budget=8u*1024*1024;
  constexpr u8 start[]="KERNEL ENTER\n";
  direct(start,sizeof(start)-1);
}

void queueMode() {
  if (mode==Mode::Early) mode=Mode::Queued;
#if PAVONIS_REMOTE
  if(mode==Mode::Queued) {
    outb(uart::base+4,11);
    outb(uart::base+1,1);
    outb(0x21,inb(0x21)&~16u);
  }
#endif
}

#if PAVONIS_HP
// Single CPU, interrupts disabled, no subsequent producers. Reuse the
// bounded polling writer without emitting a panic marker on normal exit.
void finish() {
  if (mode!=Mode::Queued) return;
  budget=4u*1024*1024;
  mode=Mode::Early;
  #if PAVONIS_REMOTE
  outb(uart::base+1,0);
  if(sent<queued) direct(tx+sent,queued-sent);
  #endif
  while (size && mode!=Mode::Off) {
    direct(buffer+head,1);
    head=(head+1)%capacity;
    --size;
  }
  for (u32 i=0;i<65536 && mode!=Mode::Off;i++)
    if (uart::status()&0x40) break;
  mode=Mode::Off;
}
#endif

void emergency() {
  if (mode==Mode::Off || mode==Mode::Panic) return;
  mode=Mode::Panic;
  budget=4u*1024*1024;
  #if PAVONIS_REMOTE
  outb(uart::base+1,0);
  if(linked) direct((const u8*)"~~",2);
  #endif
  constexpr u8 marker[]="\n!PAVONIS EMERGENCY\n";
  direct(marker,sizeof(marker)-1);
}

// Called in chunks of at most 128 bytes. Reserve a whole chunk, then
// discard to the next line boundary after overflow to avoid false suffixes.
void write(const u8* data,u32 length) {
  if (mode==Mode::Off) return;
  if (mode!=Mode::Queued) { direct(data,length); return; }
  sync::IrqGuard guard;
  if (length>capacity-size) dropping=true;
  while (length--) {
    const u8 byte=*data++;
    if (dropping) {
      if (lost!=0xffffffffu) ++lost;
      if (byte=='\n' && length<=capacity-size) dropping=false;
    } else append(byte);
  }
}

// Single consumer on the scheduler stack. No UART access under IrqGuard.
// Producers never overwrite a byte until the consumer releases its slot.
void poll() {
  if (mode!=Mode::Queued) return;
#if PAVONIS_REMOTE
  { sync::IrqGuard guard;
    interrupt();
    if(linked) { if(size<capacity/2) reportLoss(); logBurst(); return; }
  }
#endif
  u32 room=0;
  for (u32 i=0;i<64;++i) {
    u8 byte;
    {
      sync::IrqGuard guard;
      if (size<capacity/2) reportLoss();
      if (!size) break;
      byte=buffer[head];
    }
    if (!room) {
      const u8 status=uart::status();
      if (status==0xff) { mode=Mode::Off; break; }
      if (!(status&0x20)) break;
      room=burst;
    }
    uart::send(byte);
    --room;
    sync::IrqGuard guard;
    head=(head+1)%capacity;
    --size;
  }
}
}
#endif
