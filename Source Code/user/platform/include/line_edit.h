#ifndef PAVONIS_LINE_EDIT_H
#define PAVONIS_LINE_EDIT_H
#include "../../../src32/terminal_cells.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LINE_EDIT_BYTES 1024u
typedef struct {
  char text[LINE_EDIT_BYTES];
  u32 length, cursor;
} LineEditor;
static u32 line_previous(const LineEditor *e, u32 at) {
  if (!at)
    return 0;
  at--;
  while (at && ((u8)e->text[at] & 0xc0) == 0x80)
    at--;
  return at;
}
static u32 line_next(const LineEditor *e, u32 at) {
  if (at == e->length)
    return at;
  at++;
  while (at < e->length && ((u8)e->text[at] & 0xc0) == 0x80)
    at++;
  return at;
}
static void line_set(LineEditor *e, const char *s) {
  u32 i = 0;
  while (s[i] && i < LINE_EDIT_BYTES-1) {
    e->text[i] = s[i];
    i++;
  }
  e->text[i] = 0;
  e->length = e->cursor = i;
}
static int line_insert(LineEditor *e, const char *s, u32 n) {
  if (n > LINE_EDIT_BYTES-1 - e->length)
    return -1;
  for (u32 at = 0; at < n;) {
    u32 cp=0;
    const u32 bytes=text_cell::decode([&](u32 i){ return (u8)s[at+i]; },n-at,cp);
    if (!bytes || cp<32 || cp==127) { return -1; }
    at+=bytes;
  }
  for (u32 i = e->length + 1; i > e->cursor; i--)
    e->text[i + n - 1] = e->text[i - 1];
  for (u32 i = 0; i < n; i++)
    e->text[e->cursor + i] = s[i];
  e->cursor += n;
  e->length += n;
  return n ? 1 : 0;
}
static int line_key(LineEditor *e, int key) {
  u32 begin = e->cursor, end = begin;
  if (key == 331) {
    e->cursor = line_previous(e, begin);
    return begin != e->cursor;
  }
  if (key == 333) {
    e->cursor = line_next(e, begin);
    return begin != e->cursor;
  }
  if (key == 327) {
    e->cursor = 0;
    return begin != 0;
  }
  if (key == 335) {
    e->cursor = e->length;
    return begin != e->length;
  }
  if (key == 8) {
    begin = line_previous(e, begin);
    e->cursor = begin;
  } else if (key == 339)
    end = line_next(e, end);
  else
    return 0;
  if (begin == end)
    return 0;
  u32 removed = end - begin;
  for (u32 i = begin; i + removed <= e->length; i++)
    e->text[i] = e->text[i + removed];
  e->length -= removed;
  return 1;
}
#ifdef __cplusplus
}
#endif
#endif
