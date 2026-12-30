#include "klog.h"
#include "console.h"
#include "console_region.h"
#include "kernel.h"
#include "lib/kstring.h"
#include "mm/addr.h"
#include "mm/layout.h"
#define SCROLL_LINES CON_ROWS
static u32 cells[SCROLL_LINES][CON_COLS];
static u32 utf_pending,utf_minimum;
static int utf_need;
static u32 line, column;
static void blank(u32 n) {
  for (u32 i = 0; i < CON_COLS; i++)
    cells[n % SCROLL_LINES][i] = ' ';
}
static void cursor(int pos) {
  outb(0x3d4, 0x0a);
  u8 v = inb(0x3d5);
  outb(0x3d5, pos < 0 ? (v | 0x20) : (v & ~0x20));
  if (pos >= 0) {
    outb(0x3d4, 0x0e);
    outb(0x3d5, (u8)(pos >> 8));
    outb(0x3d4, 0x0f);
    outb(0x3d5, (u8)pos);
  }
}
void con_init(void) {
  // VGA attribute controller mode control, bit 3: use intensity instead
  // of blink for attribute bit 7. Preserve the other BIOS mode settings.
  (void)inb(0x3da);
  outb(0x3c0,0x10);
  const u8 mode=inb(0x3c1);
  outb(0x3c0,mode & ~8u);
  (void)inb(0x3da);
  outb(0x3c0,0x20);
  con_clear();
  outb(0x3d4, 0x0a);
  outb(0x3d5, 14);
  outb(0x3d4, 0x0b);
  outb(0x3d5, 15);
}
ConsoleView console_viewport(u32 binding) {
  return {sizeof(ConsoleView),ConsoleVersion,CON_COLS,CON_ROWS,binding,0,0};
}
// Preserve old glyph boundaries as well as validating the replacement.
int console_region(const ConsoleRegion& r,const TerminalCell* data) {
  static u8 tails[CON_ROWS][CON_COLS];
  for (u32 y=r.y;y<r.y+r.height;++y) {
    if (tails[y][r.x] || (r.x+r.width<CON_COLS && tails[y][r.x+r.width])) { return S_INVALID; }
  }
  volatile u16* video=(volatile u16*)phys_to_virt(VGA_TEXT_BASE);
  for (u32 y=0;y<r.height;++y) {
    for (u32 x=0;x<r.width;++x) {
      const auto& cell=data[y*r.stride+x];
      tails[r.y+y][r.x+x]=terminal_continuation(cell);
      video[(r.y+y)*CON_COLS+r.x+x]=display::vga(cell);
    }
  }
  if (r.final) { cursor(r.cursor==ConsoleHidden ? -1 : (int)r.cursor); }
  return S_OK;
}
void con_clear(void) {
  line = column = utf_pending = 0;
  utf_need = 0;
  for (u32 i = 0; i < SCROLL_LINES; i++)
    blank(i);
  con_flush();
}
static void put_codepoint(u32 c) {
  if (c == '\r') {
    column = 0;
    return;
  }
  if (c == '\n') {
    line++;
    column = 0;
    blank(line);
    return;
  }
  if (c == '\t') {
    do {
      con_put(' ');
    } while (column & 3);
    return;
  }
  if (c == '\b') {
    if (column)
      cells[line % SCROLL_LINES][--column] = ' ';
    return;
  }
  if (c < 32)
    c = '?';
  const u32 width=text_cell::width(c);
  if (column + (u32)width > CON_COLS) {
    line++;
    column = 0;
    blank(line);
  }
  cells[line % SCROLL_LINES][column++] = c;
  for (u32 i = 1; i < width; i++)
    cells[line % SCROLL_LINES][column++] = 0x110000;
  if (column == CON_COLS) {
    column = 0;
    line++;
    blank(line);
  }
}
void con_put(char c) {
  u8 b = (u8)c;
  if (utf_need) {
    if ((b & 0xc0) == 0x80) {
      utf_pending = (utf_pending << 6) | (b & 63);
      if (!--utf_need) {
        if (utf_pending<utf_minimum || !text_cell::scalar(utf_pending)) { utf_pending='?'; }
        put_codepoint(utf_pending);
      }
      return;
    }
    utf_need = 0;
    put_codepoint('?');
  }
  const u32 n=text_cell::bytes(b);
  if (n<=1) { put_codepoint(n ? b : '?'); return; }
  utf_pending=text_cell::initial(b,n);
  utf_minimum=text_cell::minimum(n);
  utf_need=n-1;
}
void con_write(const char* s) {
  pr_debug(s);
  while (*s)
    con_put(*s++);
}
void con_flush(void) {
  u32 start = line >= CON_ROWS ? line - CON_ROWS + 1 : 0;
  volatile u16* v = (volatile u16*)phys_to_virt(VGA_TEXT_BASE);
  for (u32 y = 0; y < CON_ROWS; y++)
    for (u32 x = 0; x < CON_COLS; x++) {
      u32 c =
          start + y <= line ? cells[(start + y) % SCROLL_LINES][x] : ' ';
      v[y * CON_COLS + x] =
          (u16)(0x0700u | (c==0x110000 ? ' ' : c<128 ? c : '?'));
    }
  u32 p = line * CON_COLS + column;
  cursor(p < start * CON_COLS ||
                 p >= (start + CON_ROWS) * CON_COLS
             ? -1
             : (int)(p - start * CON_COLS));
}
void console_panic(const char* s, u32 vector, u32 error, const u32* pc, u32 count) {
  con_clear();
  con_write("PAVONIS kernel panic\n");
  con_write(s);
  con_put('\n');
  char b[11];
  number(vector, b);
  con_write("Vector: ");
  con_write(b);
  number(error, b);
  con_write("  Error: ");
  con_write(b);
  for (u32 i=0;i<count && i<5;++i) {
    con_write(i?"\n  at 0x":"\nEIP: 0x");
    for (int shift=28;shift>=0;shift-=4) con_put("0123456789ABCDEF"[(pc[i]>>shift)&15]);
  }
  con_write("\nCPU halted; reset the virtual machine.\n");
  con_flush();
}
