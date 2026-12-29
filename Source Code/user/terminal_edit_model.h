#ifndef SINO_TERMINAL_EDIT_MODEL_H
#define SINO_TERMINAL_EDIT_MODEL_H
#include "terminal_model.h"
#include "../src32/api.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  u32 active, redraw, line, column, used, wrapped, max_rows, caret_line, caret_column;
  u32 pending, minimum, need;
  TerminalCell saved[TERMINAL_COLUMNS];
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
  m->wrapped[m->line] = (u8)v->wrapped;
  m->pending=v->pending; m->minimum=v->minimum; m->need=v->need;
  for (u32 i = 0; i < TERMINAL_COLUMNS; i++)
    m->cells[m->line][i] = v->saved[i];
}
// Withdraw the preview once for the entire batch of drained output.
static void terminal_edit_write(TerminalModel* m,TerminalEditView* v,const u8* bytes,u32 count) {
  if (v->active && count) {
    terminal_edit_restore(m,v);
    v->active=0;
    v->redraw=1;
  }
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
    v->wrapped = m->wrapped[m->line];
    v->max_rows = 0;
    for (u32 i = 0; i < TERMINAL_COLUMNS; i++)
      v->saved[i] = m->cells[m->line][i];
    v->active = 1;
  }
  terminal_edit_restore(m,v);
  m->need = 0;
  terminal_model_write(m, (const u8 *)e->text, e->cursor);
  terminal_model_finish(m);
  v->caret_line = m->line;
  v->caret_column = m->column;
  terminal_model_write(m, (const u8 *)e->text + e->cursor,
                       e->bytes - e->cursor);
  terminal_model_finish(m);
  u32 rows = (m->line + TERMINAL_HISTORY - v->line) % TERMINAL_HISTORY;
  if (rows > v->max_rows)
    v->max_rows = rows;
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
