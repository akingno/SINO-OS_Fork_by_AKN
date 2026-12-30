#ifndef PAVONIS_CONSOLE_VIEW_H
#define PAVONIS_CONSOLE_VIEW_H
#include "terminal_model.h"
#include "../../../../src32/api.h"
#ifdef __cplusplus
extern "C" {
#endif
static u16 console_vga_cell(const TerminalCell& cell) {
  const u32 glyph=terminal_continuation(cell) ? ' ' :
                  cell.codepoint>=32 && cell.codepoint<127 ? cell.codepoint : '?';
  return (u16)(glyph | ((cell.foreground&15)<<8) | ((cell.background&15)<<12));
}
static void console_view_frame(const TerminalModel *m, TerminalCursor cursor,
                               ConsoleFrame *frame) {
  frame->cursor = CONSOLE_COLUMNS * CONSOLE_ROWS;
  for (u32 y = 0; y < CONSOLE_ROWS; y++) {
    const auto row=terminal_model_visible(m,cursor,y);
    for (u32 x = 0; x < CONSOLE_COLUMNS; x++) {
      frame->cells[y * CONSOLE_COLUMNS + x] =
          row.cells && x<m->columns ? console_vga_cell(row.cells[x]) : (u16)(0x0720 | (m->editBackground<<12));
    }
    if (row.cursor<CONSOLE_COLUMNS)
      frame->cursor = y * CONSOLE_COLUMNS + row.cursor;
  }
}
#ifdef __cplusplus
}
#endif
#endif
