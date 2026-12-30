#pragma once
#include "types.h"
constexpr u32 TerminalMaxColumns=240, TerminalMaxRows=100;
constexpr bool terminal_dimensions(u32 w,u32 h) {
  return w && w<=TerminalMaxColumns && h && h<=TerminalMaxRows;
}
struct TerminalCell {
  u32 codepoint;
  u8 foreground, background;
  u16 attributes;
};
static_assert(sizeof(TerminalCell)==8,"logical text cell");
constexpr u16 TERMINAL_CELL_CONTINUATION=1;
constexpr bool terminal_continuation(const TerminalCell& cell) {
  return (cell.attributes&TERMINAL_CELL_CONTINUATION)!=0;
}
namespace text_cell {
constexpr bool scalar(u32 cp) {
  return cp<=0x10ffff && !(cp>=0xd800 && cp<=0xdfff);
}
// Conservative wide ranges. Combining sequences are not composed.
constexpr u32 width(u32 cp) {
  return (cp>=0x1100 && cp<=0x115f) || (cp>=0x2e80 && cp<=0xa4cf) ||
         (cp>=0xac00 && cp<=0xd7a3) || (cp>=0xf900 && cp<=0xfaff) ||
         (cp>=0xfe10 && cp<=0xfe6f) || (cp>=0xff01 && cp<=0xff60) ||
         (cp>=0xffe0 && cp<=0xffe6) || (cp>=0x1f300 && cp<=0x1faff) ||
         (cp>=0x20000 && cp<=0x3fffd) ? 2u : 1u;
}
constexpr u32 bytes(u8 lead) {
  return lead<128 ? 1 : lead<0xc2 ? 0 : lead<0xe0 ? 2 : lead<0xf0 ? 3 : lead<=0xf4 ? 4 : 0;
}
constexpr u32 minimum(u32 n) { return n==4 ? 65536 : n==3 ? 2048 : n==2 ? 128 : 0; }
constexpr u32 initial(u8 b,u32 n) { return n==1 ? b : b & (0x7fu>>n); }
template<class Read>
inline u32 decode(Read at,u32 available,u32& cp) {
  if (!available) { return 0; }
  u8 b=at(0);
  u32 n=bytes(b);
  if (!n || n>available) { return 0; }
  cp=initial(b,n);
  for (u32 i=1;i<n;++i) {
    b=at(i);
    if ((b&192)!=128) { return 0; }
    cp=(cp<<6)|(b&63);
  }
  return cp>=minimum(n) && scalar(cp) ? n : 0;
}
}
