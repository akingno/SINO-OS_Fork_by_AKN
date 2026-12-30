#ifndef PAVONIS_TERMINAL_EDIT_MODEL_H
#define PAVONIS_TERMINAL_EDIT_MODEL_H
#include "terminal_model.h"
#include "../../../../src32/api.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  u32 active, redraw, line, column, used, below, max_rows, caret_line, caret_column;
  u32 pending, minimum, need;
  u8 wrapped[TERMINAL_ROWS];
  TerminalCell saved[TERMINAL_ROWS][TERMINAL_COLUMNS];
} TerminalEditView;
static TerminalCursor terminal_edit_cursor(const TerminalModel* m,const TerminalEditView* v) {
  return v->active ? TerminalCursor{v->caret_line,v->caret_column} : terminal_model_cursor(m);
}
static void terminal_edit_restore(TerminalModel* m, const TerminalEditView* v) {
  m->line = v->line;
  m->column = v->column > m->columns ? m->columns : v->column;
  u32 evicted = v->used + v->max_rows > TERMINAL_HISTORY
                    ? v->used + v->max_rows - TERMINAL_HISTORY
                    : 0;
  m->used = v->used > evicted ? v->used - evicted : 1;
  m->below=v->below;
  m->pending=v->pending; m->minimum=v->minimum; m->need=v->need;
  for (u32 y=0;y<=v->below;y++) {
    const u32 row=(m->line+y)%TERMINAL_HISTORY;
    m->wrapped[row]=v->wrapped[y];
    for (u32 x=0;x<TERMINAL_COLUMNS;x++) m->cells[row][x]=v->saved[y][x];
  }
}
// Called only at the stream position following the previous foreground.
static inline void terminal_edit_handoff(TerminalModel* m,TerminalEditView* v) {
  m->csi={};
  m->need=m->minimum=m->pending=0;
  v->need=v->minimum=v->pending=0;
  m->colors=terminal_default;
  m->editBackground=0;
  m->hidden=false;
  u32 advance=0;
  for (u32 y=0;y<=m->below;y++) {
    const auto* row=m->cells[(m->line+y)%TERMINAL_HISTORY];
    for (u32 x=y ? 0 : m->column;x<m->columns;x++) {
      if (row[x].codepoint!=' ') { advance=y+1; break; }
    }
  }
  while (advance) { terminal_model_newline(m,0); --advance; }
  // Browsing belongs to the user. The edit layer pins the new prompt.
}
// Withdraw the preview once for the entire batch of drained output.
static void terminal_edit_write(TerminalModel* m,TerminalEditView* v,const u8* bytes,u32 count) {
  if (v->active && count) {
    terminal_edit_restore(m,v);
    v->active=0;
    v->redraw=1;
  }
  if (count) { m->editBackground=0; }
  terminal_model_write(m,bytes,count);
}
static void terminal_edit_apply(TerminalModel *m, TerminalEditView *v,
                                const TerminalEdit *e) {
  v->redraw=0;
  u32 browsing = m->scroll;
  if (e->action == 2) {
    terminal_model_init(m, m->columns, m->rows);
    v->active = 0;
    browsing = 0;
  }
  if (!v->active) {
    v->pending=m->pending; v->minimum=m->minimum; v->need=m->need;
    v->line = m->line;
    v->column = m->column;
    v->used = m->used;
    v->below=m->below;
    v->max_rows = 0;
    for (u32 y=0;y<=m->below;y++) {
      const u32 row=(m->line+y)%TERMINAL_HISTORY;
      v->wrapped[y]=m->wrapped[row];
      for (u32 x=0;x<TERMINAL_COLUMNS;x++) v->saved[y][x]=m->cells[row][x];
    }
    v->active = 1;
  }
  terminal_edit_restore(m,v);
  const auto colors=m->colors;
  m->colors=terminal_default;
  m->need = 0;
  // Edit text is data, never a continuation of the output CSI parser.
  u32 run=0;
  m->editBackground=e->runs ? e->styles[0].background : 0;
  auto draw=[&](u32 i) {
    if (e->runs) {
      if (i==e->styles[run].end) { ++run; }
      m->colors={e->styles[run].foreground,e->styles[run].background};
    }
    terminal_model_byte(m,(u8)e->text[i]);
  };
  for (u32 i=0;i<e->cursor;i++) { draw(i); }
  terminal_model_finish(m);
  v->caret_line = m->line;
  v->caret_column = m->column;
  for (u32 i=e->cursor;i<e->bytes;i++) { draw(i); }
  terminal_model_finish(m);
  if (e->runs) {
    for (u32 x=m->column;x<m->columns;++x) {
      auto& cell=m->cells[m->line][x];
      if (cell.codepoint!=' ') { break; }
      cell.background=m->editBackground;
      // The VGA underline inherits the blank cell's foreground. A previous
      // colored newline (e.g. canceled) may have filled this row in red.
      cell.foreground=cell.background==terminal_default.foreground ? 0 : terminal_default.foreground;
    }
  }
  m->colors=colors;
  u32 rows = (m->line + TERMINAL_HISTORY - v->line) % TERMINAL_HISTORY;
  if (rows > v->below + v->max_rows)
    v->max_rows = rows-v->below;
  if (e->action == 1) {
    terminal_model_codepoint(m, '\n');
    v->active = 0;
  } else {
    u32 distance =
        (m->line + TERMINAL_HISTORY - v->caret_line) % TERMINAL_HISTORY;
    m->scroll = distance >= m->rows ? distance - m->rows + 1 : 0;
  }
  if (browsing) {
    u32 maximum = m->used > m->rows ? m->used - m->rows : 0;
    m->scroll = browsing > maximum ? maximum : browsing;
  }
}
// Only a newly received frame may clear history or commit a line.
static bool terminal_edit_flush(TerminalModel* m,TerminalEditView* v,TerminalEdit* frame,bool received) {
  if (!received && !v->redraw) return false;
  if (!received) frame->action=0;
  terminal_edit_apply(m,v,frame);
  return true;
}
#ifdef __cplusplus
}
#endif
#endif
