#pragma once
#include "api.h"
namespace display {
inline bool valid(const ConsoleRegion& r,u32 columns,u32 rows) {
  if (r.size!=sizeof(r) || r.version!=ConsoleVersion || !r.address ||
      !r.width || !r.height || r.width>columns || r.height>rows ||
      r.x>columns-r.width || r.y>rows-r.height || r.stride<r.width ||
      r.height>ConsoleCellBudget/r.stride || r.final>1) { return false; }
  const u32 bytes=((r.height-1)*r.stride+r.width)*sizeof(TerminalCell);
  return r.bytes==bytes && bytes-1<=~r.address && (r.cursor==ConsoleHidden ||
         (r.final && r.cursor<columns*rows));
}
inline bool validCells(const ConsoleRegion& r,const TerminalCell* data) {
  for (u32 y=0;y<r.height;++y) {
    bool tail=false;
    for (u32 x=0;x<r.width;++x) {
      const TerminalCell& cell=data[y*r.stride+x];
      if (cell.foreground>15 || cell.background>15) { return false; }
      if (tail) {
        if (cell.attributes!=TERMINAL_CELL_CONTINUATION || cell.codepoint) { return false; }
        tail=false;
      } else {
        if (cell.attributes || !text_cell::scalar(cell.codepoint) ||
            cell.codepoint<32 || cell.codepoint==127) { return false; }
        tail=text_cell::width(cell.codepoint)==2;
      }
    }
    if (tail) { return false; }
  }
  return true;
}
inline u16 vga(const TerminalCell& cell) {
  const u32 glyph=terminal_continuation(cell) ? ' ' :
                  cell.codepoint>=32 && cell.codepoint<127 ? cell.codepoint : '?';
  return (u16)(glyph | (cell.foreground<<8) | (cell.background<<12));
}
}
