#pragma once
#include "kernel.h"

namespace uart {
constexpr u16 base = 0x3f8;
inline u8 status() { return inb(base+5); }
inline void send(u8 byte) { outb(base,byte); }
inline void init(bool irq) {
  outb(base+3,3); // DLAB off, 8N1
  outb(base+1,0);
  outb(base+3,0x83);
  outb(base,1); // 115200
  outb(base+1,0);
  outb(base+3,3);
  outb(base+2,7);
  outb(base+4,irq ? 11 : 3); // OUT2 gates IRQ4
}
}
