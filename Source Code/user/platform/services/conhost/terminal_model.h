#ifndef PAVONIS_TERMINAL_MODEL_H
#define PAVONIS_TERMINAL_MODEL_H
#include "../../../../src32/terminal_cells.h"
#if __STDC_HOSTED__
#include <stdlib.h>
#else
#include "../../include/sdk.h"
#endif
constexpr u32 TERMINAL_HISTORY=128;
static_assert(TERMINAL_HISTORY>=TerminalMaxRows,"history includes live rows");
struct CellRows {
  TerminalCell* data;
  u32 stride;
  TerminalCell* operator[](u32 row) { return data+row*stride; }
  const TerminalCell* operator[](u32 row) const { return data+row*stride; }
};
struct TerminalColors { u8 foreground, background; };
static constexpr TerminalColors terminal_default={7,0};
struct TerminalCSI {
  u16 args[8];
  u8 state, length, count;
  bool privateMode;
};
// The second ring backs an edit preview, even when a single input wraps
// around the history on a one-column terminal.
struct TerminalModel {
  CellRows cells,saved;
  u8 wrapped[TERMINAL_HISTORY]; // 0 hard, 1 soft, 2 soft with one unused cell
  u32 columns, rows, line, column, used, scroll;
  u32 pending, minimum, need;
  u32 below; // live rows following the write cursor, independent of scrollback
  bool hidden;
  TerminalColors colors;
  u8 editBackground;
  TerminalCSI csi;
};
static TerminalCell terminal_cell(const TerminalModel* m,u32 cp,u16 attributes=0) {
  return {cp,m->colors.foreground,m->colors.background,attributes};
}
typedef struct { u32 line, column; } TerminalCursor;
static TerminalCursor terminal_model_cursor(const TerminalModel* m) {
  return {m->line,m->column};
}

static void terminal_model_blank(TerminalModel *m, u32 row) {
  for (u32 i = 0; i < m->columns; i++)
    m->cells[row][i] = terminal_cell(m,' ');
}
static inline void terminal_model_release(TerminalModel* m) {
  free(m->cells.data);
  *m={};
}
using CellAllocator=void* (*)(u32);
static inline void* terminal_allocate(u32 size) { return malloc(size); }
static bool terminal_model_init(TerminalModel* m,u32 columns,u32 rows,CellAllocator allocate=terminal_allocate) {
  if (!terminal_dimensions(columns,rows)) { return false; }
  const u64 bytes=(u64)columns*TERMINAL_HISTORY*sizeof(TerminalCell)*2;
  if (bytes>~0u) { return false; }
  auto* data=m->cells.data;
  if (!data || columns!=m->columns) {
    data=static_cast<TerminalCell*>(allocate((u32)bytes));
    if (!data) { return false; }
    free(m->cells.data);
  }
  *m={};
  m->columns=columns;
  m->rows=rows;
  m->cells={data,columns};
  m->saved={data+columns*TERMINAL_HISTORY,columns};
  m->colors=terminal_default;
  for (u32 i=0;i<TERMINAL_HISTORY;++i) { terminal_model_blank(m,i); }
  m->used=1;
  return true;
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
  } while (column < m->columns && terminal_continuation(row[column]));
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
      const bool padded=m->wrapped[m->line]==2;
      m->line = (m->line + TERMINAL_HISTORY - 1) % TERMINAL_HISTORY;
      if (m->below) ++m->below;
      else --m->used;
      m->column = m->columns - (padded && m->cells[m->line][m->columns-1].codepoint==' ' ? 1u : 0u);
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
  u32 width=text_cell::width(cp);
  if (width>m->columns) { cp='?'; width=1; }
  if (m->column + width > m->columns) {
    terminal_model_newline(m,m->column==m->columns ? 1 : 2);
  }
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
  const u32 n=text_cell::bytes(byte);
  if (n<=1) { terminal_model_codepoint(m,n ? byte : '?'); return; }
  m->pending=text_cell::initial(byte,n);
  m->need=n-1;
  m->minimum=text_cell::minimum(n);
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
  u32 cursor; // m->columns when hidden
};
static TerminalVisibleRow terminal_model_visible(const TerminalModel* m,TerminalCursor caret,u32 y) {
  if (y>=m->rows || y>=m->used) return {nullptr,m->columns};
  const bool pinned=m->scroll && y==m->rows-1;
  const u32 row=pinned ? caret.line : terminal_model_row(m,y);
  if (row>=TERMINAL_HISTORY) return {nullptr,m->columns};
  const bool show=!m->hidden && (pinned || (!m->scroll && row==caret.line)) && caret.column<m->columns;
  return {m->cells[row],show ? caret.column : m->columns};
}
// Build an independent candidate. Preserve hard breaks, join soft-wrapped
// rows, and track the write cursor and scroll anchor in chronological order.
static inline bool terminal_model_prepare(const TerminalModel& old,TerminalModel& next,
                                          u32 width,u32 height,CellAllocator alloc=terminal_allocate) {
  if (&next==&old || next.cells.data || !terminal_model_init(&next,width,height,alloc)) { return false; }
  const u32 oldest=(old.line+old.below+TERMINAL_HISTORY+1-old.used)%TERMINAL_HISTORY;
  const u32 anchor=terminal_model_row(&old,0);
  u32 y=0,caretY=0,caretX=0,anchorY=0;
  for (u32 i=0;i<old.used;++i) {
    const u32 r=(oldest+i)%TERMINAL_HISTORY;
    if (i && !old.wrapped[r]) { terminal_model_newline(&next,0); ++y; }
    if (r==anchor) { anchorY=y; }
    const auto* row=old.cells[r];
    u32 end=old.columns;
    const u32 keep=r==old.line ? old.column : 0;
    const u8 wrap=i+1==old.used ? 0 : old.wrapped[(r+1)%TERMINAL_HISTORY];
    if (wrap==2 && end>keep && row[end-1].codepoint==' ') { --end; }
    if (!wrap) {
      while (end>keep && row[end-1].codepoint==' ' && !row[end-1].background) { --end; }
    }
    for (u32 x=0;x<=end;++x) {
      if (r==old.line && x==old.column) { caretY=y; caretX=next.column; }
      if (x==end || terminal_continuation(row[x])) { continue; }
      next.colors={row[x].foreground,row[x].background};
      const u32 before=next.line;
      terminal_model_codepoint(&next,row[x].codepoint);
      if (before!=next.line) {
        ++y;
        if (x==0 && r==anchor) { anchorY=y; }
        if (r==old.line && x==old.column) { caretY=y; caretX=0; }
      }
    }
  }
  next.below=y-caretY<height ? y-caretY : height-1;
  next.line=(next.line+TERMINAL_HISTORY-next.below)%TERMINAL_HISTORY;
  next.column=caretX;
  if (old.scroll && y+1>height+anchorY) {
    const u32 offset=y+1-height-anchorY;
    next.scroll=offset>next.used-height ? next.used-height : offset;
  }
  next.colors=old.colors; next.hidden=old.hidden; next.editBackground=old.editBackground;
  next.pending=old.pending; next.need=old.need; next.minimum=old.minimum; next.csi=old.csi;
  return true;
}
#include "terminal_control.h"
#endif
