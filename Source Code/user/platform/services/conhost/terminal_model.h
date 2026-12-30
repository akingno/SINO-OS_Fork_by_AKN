#ifndef PAVONIS_TERMINAL_MODEL_H
#define PAVONIS_TERMINAL_MODEL_H
#include "../../../../src32/types.h"
#ifdef __cplusplus
extern "C" {
#endif
#define TERMINAL_COLUMNS 120u
#define TERMINAL_ROWS 35u
#define TERMINAL_HISTORY 128u
enum { TERMINAL_CELL_CONTINUATION = 1 };
typedef struct {
  u32 codepoint;
  u8 foreground, background;
  u16 attributes;
} TerminalCell;
static_assert(sizeof(TerminalCell)==8,"logical text cell");
struct TerminalColors { u8 foreground, background; };
static constexpr TerminalColors terminal_default={7,0};
static bool terminal_continuation(const TerminalCell& cell) {
  return (cell.attributes & TERMINAL_CELL_CONTINUATION)!=0;
}

struct TerminalCSI {
  u16 args[8];
  u8 state, length, count;
  bool privateMode;
};
/* Frontend-owned history and streaming UTF-8 decoder. Non-ASCII occupies
 * three model cells. Only the leading cell carries a scalar. */
typedef struct {
  TerminalCell cells[TERMINAL_HISTORY][TERMINAL_COLUMNS];
  u8 wrapped[TERMINAL_HISTORY];
  u32 columns, rows, line, column, used, scroll;
  u32 pending, minimum, need;
  u32 below; // live rows following the write cursor, independent of scrollback
  bool hidden;
  TerminalColors colors;
  u8 editBackground;
  TerminalCSI csi;
} TerminalModel;
static TerminalCell terminal_cell(const TerminalModel* m,u32 cp,u16 attributes=0) {
  return {cp,m->colors.foreground,m->colors.background,attributes};
}
typedef struct { u32 line, column; } TerminalCursor;
static TerminalCursor terminal_model_cursor(const TerminalModel* m) {
  return {m->line,m->column};
}

static void terminal_model_blank(TerminalModel *m, u32 row) {
  for (u32 i = 0; i < TERMINAL_COLUMNS; i++)
    m->cells[row][i] = terminal_cell(m,' ');
}
static void terminal_model_resize(TerminalModel *m, u32 columns, u32 rows) {
  if (columns < 4)
    columns = 4;
  if (columns > TERMINAL_COLUMNS)
    columns = TERMINAL_COLUMNS;
  if (!rows)
    rows = 1;
  if (rows > TERMINAL_ROWS)
    rows = TERMINAL_ROWS;
  m->columns = columns;
  m->rows = rows;
  if (m->below>=rows) {
    m->line=(m->line+m->below-rows+1)%TERMINAL_HISTORY;
    m->below=rows-1;
  }
  if (m->column > columns)
    m->column = columns;
  u32 maximum = m->used > rows ? m->used - rows : 0;
  if (m->scroll > maximum)
    m->scroll = maximum;
}
static void terminal_model_init(TerminalModel *m, u32 columns, u32 rows) {
  u8 *bytes = (u8 *)m;
  for (u32 i = 0; i < sizeof(*m); i++)
    bytes[i] = 0;
  m->colors=terminal_default;
  m->editBackground=0;
  for (u32 i = 0; i < TERMINAL_HISTORY; i++)
    terminal_model_blank(m, i);
  m->used = 1;
  terminal_model_resize(m, columns, rows);
}
static void terminal_model_newline(TerminalModel *m, int wrapped) {
  m->line = (m->line + 1) % TERMINAL_HISTORY;
  m->column = 0;
  m->wrapped[m->line] = (u8)wrapped;
  if (m->below) { --m->below; return; }
  if (m->used < TERMINAL_HISTORY)
    m->used++;
  terminal_model_blank(m, m->line);
  if (m->scroll) {
    u32 maximum = m->used > m->rows ? m->used - m->rows : 0;
    if (m->scroll < maximum) m->scroll++;
  }
}
static void terminal_model_erase(TerminalModel *m, u32 column) {
  TerminalCell *row = m->cells[m->line];
  while (column && terminal_continuation(row[column]))
    column--;
  do {
    row[column++] = terminal_cell(m,' ');
  } while (column < TERMINAL_COLUMNS && terminal_continuation(row[column]));
}
static void terminal_model_codepoint(TerminalModel *m, u32 cp) {
  if (cp == '\r') {
    m->column = 0;
    return;
  }
  if (cp == '\n') {
    terminal_model_newline(m, 0);
    return;
  }
  if (cp == '\b') {
    if (!m->column && m->wrapped[m->line] && m->below+1<m->rows && m->used>m->below+1) {
      m->line = (m->line + TERMINAL_HISTORY - 1) % TERMINAL_HISTORY;
      if (m->below) ++m->below;
      else --m->used;
      m->column = m->columns;
    }
    if (m->column) {
      m->column--;
      while (m->column && terminal_continuation(m->cells[m->line][m->column]))
        m->column--;
      terminal_model_erase(m, m->column);
    }
    return;
  }
  if (cp == '\t') {
    u32 spaces = 4 - m->column % 4;
    for (u32 i = 0; i < spaces; i++)
      terminal_model_codepoint(m, ' ');
    return;
  }
  if (cp < 32 || cp == 127 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
    cp = '?';
  u32 width = cp >= 128 ? 3 : 1;
  if (m->column + width > m->columns)
    terminal_model_newline(m, 1);
  for (u32 i = 0; i < width; i++)
    terminal_model_erase(m, m->column + i);
  m->cells[m->line][m->column++] = terminal_cell(m,cp);
  for (u32 i = 1; i < width; i++)
    m->cells[m->line][m->column++] = terminal_cell(m,0,TERMINAL_CELL_CONTINUATION);
}
static void terminal_model_byte(TerminalModel *m, u8 byte) {
  if (m->need) {
    if ((byte & 0xc0) == 0x80) {
      m->pending = (m->pending << 6) | (byte & 63);
      if (!--m->need) {
        u32 cp = m->pending;
        if (cp < m->minimum)
          cp = '?';
        terminal_model_codepoint(m, cp);
      }
      return;
    }
    m->need = 0;
    terminal_model_codepoint(m, '?');
  }
  if (byte < 128)
    terminal_model_codepoint(m, byte);
  else if (byte >= 0xc2 && byte <= 0xdf) {
    m->pending = byte & 31;
    m->need = 1;
    m->minimum = 128;
  } else if (byte >= 0xe0 && byte <= 0xef) {
    m->pending = byte & 15;
    m->need = 2;
    m->minimum = 2048;
  } else if (byte >= 0xf0 && byte <= 0xf4) {
    m->pending = byte & 7;
    m->need = 3;
    m->minimum = 65536;
  } else
    terminal_model_codepoint(m, '?');
}
static void terminal_model_finish(TerminalModel *m) {
  if (m->need) {
    m->need = 0;
    terminal_model_codepoint(m, '?');
  }
}
static void terminal_model_scroll(TerminalModel *m, int amount) {
  int next = (int)m->scroll + amount;
  u32 maximum = m->used > m->rows ? m->used - m->rows : 0;
  if (next < 0)
    next = 0;
  m->scroll = (u32)next > maximum ? maximum : (u32)next;
}
static u32 terminal_model_row(const TerminalModel *m, u32 visible) {
  u32 shown = m->used < m->rows ? m->used : m->rows;
  return (m->line + m->below + TERMINAL_HISTORY + 1 - shown - m->scroll + visible) %
         TERMINAL_HISTORY;
}
// A borrowed row is valid until the next model mutation. During scrollback
// the last row follows the live caret, even for a wrapped preview.
struct TerminalVisibleRow {
  const TerminalCell* cells;
  u32 cursor; // TERMINAL_COLUMNS when hidden
};
static TerminalVisibleRow terminal_model_visible(const TerminalModel* m,TerminalCursor caret,u32 y) {
  if (y>=m->rows || y>=m->used) return {nullptr,TERMINAL_COLUMNS};
  const bool pinned=m->scroll && y==m->rows-1;
  const u32 row=pinned ? caret.line : terminal_model_row(m,y);
  if (row>=TERMINAL_HISTORY) return {nullptr,TERMINAL_COLUMNS};
  const bool show=!m->hidden && (pinned || (!m->scroll && row==caret.line)) && caret.column<m->columns;
  return {m->cells[row],show ? caret.column : TERMINAL_COLUMNS};
}
#include "terminal_control.h"
#ifdef __cplusplus
}
#endif
#endif
