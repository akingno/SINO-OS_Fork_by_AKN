/* Hosted assertions against the frontend's actual text model. */
#include <stdio.h>
#include <string.h>
#include "../../user/console_view.h"
#include "../../user/terminal_edit_model.h"
static TerminalModel other_model;
static int terminal_model_selftest(TerminalModel *m) {
#define REQUIRE_MODEL(test) \
  do {                      \
    if (!(test))            \
      return __LINE__;      \
  } while (0)
  terminal_model_init(m, 8, 3);
  terminal_model_write(m, (const u8 *)"abc\rX\tZ", 7);
  REQUIRE_MODEL(m->cells[0][0].codepoint == 'X' && m->cells[0][4].codepoint == 'Z');
  terminal_model_write(m, (const u8 *)"\n\xe4\xbd", 3);
  REQUIRE_MODEL(m->need == 1 && m->column == 0);
  terminal_model_write(m, (const u8 *)"\xa0\xe5\xa5\xbd", 4);
  REQUIRE_MODEL(m->cells[1][0].codepoint == 0x4f60 && m->cells[1][3].codepoint == 0x597d &&
                m->column == 6);
  terminal_model_write(m, (const u8 *)"\b!", 2);
  REQUIRE_MODEL(m->column == 4 && m->cells[1][3].codepoint == '!' &&
                m->cells[1][4].codepoint == ' ');
  terminal_model_write(m, (const u8 *)"\rQ", 2);
  REQUIRE_MODEL(m->cells[1][0].codepoint == 'Q' && m->cells[1][1].codepoint == ' ' &&
                m->cells[1][2].codepoint == ' ');
  const u8 bad[] = {0, 'X', 27, 'Y', 0xe0, 0x80, 0x80, 0xed, 0xa0, 0x80};
  terminal_model_init(m, 40, 3);
  terminal_model_write(m, bad, sizeof(bad));
  REQUIRE_MODEL(m->cells[0][0].codepoint == '?' && m->cells[0][1].codepoint == 'X' &&
                m->cells[0][2].codepoint == '?' && m->cells[0][3].codepoint == 'Y' &&
                m->cells[0][4].codepoint == '?' && m->cells[0][5].codepoint == '?');
  terminal_model_write(m, (const u8 *)"\xf4\x90\x80\x80\xc2Z\xf0\x9f", 9);
  terminal_model_finish(m);
  REQUIRE_MODEL(m->cells[0][6].codepoint == '?' && m->cells[0][7].codepoint == '?' &&
                m->cells[0][8].codepoint == 'Z' && m->cells[0][9].codepoint == '?');
  terminal_model_init(m, 4, 2);
  terminal_model_write(m, (const u8 *)"1234\nA", 6);
  REQUIRE_MODEL(m->used == 2 && m->cells[1][0].codepoint == 'A');
  terminal_model_init(m, 4, 2);
  terminal_model_write(m, (const u8 *)"12345\b\b", 7);
  REQUIRE_MODEL(m->line == 0 && m->column == 3 && m->cells[0][3].codepoint == ' ');
  for (int i = 0; i < 300; i++)
    terminal_model_write(m, (const u8 *)"x\n", 2);
  REQUIRE_MODEL(m->used == TERMINAL_HISTORY && m->line < TERMINAL_HISTORY);
  terminal_model_scroll(m, 1000);
  REQUIRE_MODEL(m->scroll == TERMINAL_HISTORY - 2);
  terminal_model_scroll(m, -1000);
  REQUIRE_MODEL(m->scroll == 0);
  terminal_model_init(&other_model, 4, 2);
  REQUIRE_MODEL(other_model.used == 1 && other_model.cells[0][0].codepoint == ' ' &&
                m->used > 1);
  terminal_model_resize(m, 80, 25);
  REQUIRE_MODEL(m->columns == 80 && m->rows == 25 && m->column <= 80);
  terminal_model_init(m, 80, 25);
  static_assert(sizeof(ConsoleFrame)==4004);
  ConsoleFrame frame, second;
  terminal_model_write(m,(const u8*)"\xe4\xbd\xa0!",4);
  for (int i=0;i<26;i++) terminal_model_codepoint(m,'\n');
  terminal_model_scroll(m,2);
  const auto cursor=terminal_model_cursor(m);
  const auto visible=terminal_model_visible(m,cursor,0);
  REQUIRE_MODEL(visible.cells==m->cells[0] && visible.cells[0].codepoint==0x4f60);
  other_model=*m;
  console_view_frame(m,cursor,&frame);
  console_view_frame(m,cursor,&second);
  REQUIRE_MODEL(!memcmp(&frame,&second,sizeof(frame)) && !memcmp(m,&other_model,sizeof(*m)));
  REQUIRE_MODEL(frame.cells[0]=='?' && frame.cells[1]==' ' && frame.cells[2]==' ' &&
                frame.cells[3]=='!' && frame.cursor==24*80);
  terminal_model_scroll(m,-2);
  console_view_frame(m,cursor,&second);
  REQUIRE_MODEL(second.cells[0]==' ');
  terminal_model_scroll(m,2);
  console_view_frame(m,cursor,&second);
  REQUIRE_MODEL(!memcmp(&frame,&second,sizeof(frame)) && !memcmp(m,&other_model,sizeof(*m)));
  terminal_model_scroll(m,-2);
  for (int i=0;i<79;i++) terminal_model_codepoint(m,'x');
  console_view_frame(m,terminal_model_cursor(m),&frame);
  REQUIRE_MODEL(frame.cursor==1999);
  terminal_model_codepoint(m,'!');
  console_view_frame(m,terminal_model_cursor(m),&frame);
  REQUIRE_MODEL(frame.cells[1999]=='!' && frame.cursor==2000);
  /* Normal layout, anchored history, pinned live input and ring eviction. */
  terminal_model_init(m, 80, 25);
  TerminalEditView v = {};
  terminal_model_write(m, (const u8 *)"hello\n$ ", 8);
  console_view_frame(m, terminal_model_cursor(m), &frame);
  REQUIRE_MODEL(frame.cursor == 82 && frame.cells[80] == '$' && frame.cells[24 * 80] == ' ');
  for (u32 i = 0; i < 60; i++) {
    terminal_model_codepoint(m, 'A' + i % 26);
    terminal_model_codepoint(m, '\n');
  }
  TerminalEdit e = {}; e.bytes = e.cursor = 7;
  const char *prompt = "$ draft";
  for (u32 i = 0; i < e.bytes; i++) e.text[i] = prompt[i];
  terminal_edit_apply(m, &v, &e);
  terminal_model_scroll(m, 23);
  u32 top = terminal_model_row(m, 0), offset = m->scroll;
  terminal_edit_apply(m, &v, &e);
  REQUIRE_MODEL(m->scroll == offset && terminal_model_row(m, 0) == top);
  console_view_frame(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cells[24 * 80] == '$' && frame.cells[24 * 80 + 2] == 'd');
  REQUIRE_MODEL(frame.cursor == 24 * 80 + 7 && frame.cells[0] == m->cells[top][0].codepoint);
  terminal_model_scroll(m, -1000);
  REQUIRE_MODEL(m->scroll == 0);
  v.active = 0;
  terminal_model_scroll(m, 23);
  top = terminal_model_row(m, 0);
  terminal_model_write(m, (const u8 *)"x\ny\n", 4);
  REQUIRE_MODEL(terminal_model_row(m, 0) == top && m->scroll == 25);
  terminal_model_scroll(m, 1000);
  REQUIRE_MODEL(m->scroll == m->used - m->rows);
  for (u32 i = 0; i < 180; i++) terminal_model_write(m, (const u8 *)"z\n", 2);
  REQUIRE_MODEL(m->used == TERMINAL_HISTORY && m->scroll == TERMINAL_HISTORY - m->rows);
  REQUIRE_MODEL(terminal_model_row(m, 0) == (m->line + 1) % TERMINAL_HISTORY);
  console_view_frame(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cursor == 24 * 80 && frame.cells[24 * 80] == ' ');
  /* A wrapped input pins the caret row, even when it is not the last model row. */
  m->scroll = 0; v.active = 0;
  e.bytes = 170; e.cursor = 90;
  for (u32 i = 0; i < e.bytes; i++) e.text[i] = 'a' + i / 80;
  terminal_edit_apply(m, &v, &e);
  terminal_model_scroll(m, 23);
  console_view_frame(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cursor == 24 * 80 + 10 && frame.cells[24 * 80] == 'b');
  e.action = 2; e.bytes = e.cursor = 7;
  terminal_edit_apply(m, &v, &e);
  REQUIRE_MODEL(!m->scroll && m->used == 1);
#undef REQUIRE_MODEL
  return 0;
}

static TerminalModel model;
int main(void) {
  int failed = terminal_model_selftest(&model);
  if (failed) {
    printf("TERMINAL MODEL FAIL line=%d\n", failed);
    return 1;
  }
  puts("TERMINAL MODEL PASS");
  return 0;
}
