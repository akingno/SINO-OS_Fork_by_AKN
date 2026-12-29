#ifndef SINO_CONSOLE_VIEW_H
#define SINO_CONSOLE_VIEW_H
#include "terminal_model.h"
#include "../src32/api.h"
#ifdef __cplusplus
extern "C" {
#endif
// ConsolePresent consumes the low byte. The kernel still supplies attribute 07.
static u16 console_vga_glyph(const TerminalCell& cell) {
  if (terminal_continuation(cell)) return ' ';
  return cell.codepoint>=32 && cell.codepoint<127 ? (u16)cell.codepoint : '?';
}
static void console_view_frame(const TerminalModel *m, TerminalCursor cursor,
                               ConsoleFrame *frame) {
  frame->cursor = CONSOLE_COLUMNS * CONSOLE_ROWS;
  for (u32 y = 0; y < CONSOLE_ROWS; y++) {
    const auto row=terminal_model_visible(m,cursor,y);
    for (u32 x = 0; x < CONSOLE_COLUMNS; x++) {
      frame->cells[y * CONSOLE_COLUMNS + x] =
          row.cells && x<m->columns ? console_vga_glyph(row.cells[x]) : ' ';
    }
    if (row.cursor<CONSOLE_COLUMNS)
      frame->cursor = y * CONSOLE_COLUMNS + row.cursor;
  }
}
#ifdef __cplusplus
}
#endif
#endif
