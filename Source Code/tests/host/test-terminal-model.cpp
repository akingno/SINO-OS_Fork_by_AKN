/* Hosted assertions against the frontend's actual text model. */
#include <stdio.h>
#include <assert.h>
#include "../../src32/framebuffer.h"
#include "../../src32/console_region.h"
#include <string.h>
#include "../../user/platform/services/conhost/console_view.h"
#include "../../user/platform/services/conhost/terminal_edit_model.h"
struct VgaSnapshot { u32 cursor; u16 cells[80*25]; };
static void capture(const TerminalModel* m,TerminalCursor caret,VgaSnapshot* out) {
  TerminalCell stripe[ConsoleCellBudget];
  ConsoleView v{sizeof(v),ConsoleVersion,80,25,1,1,1};
  int rc=console_view_draw(*m,caret,v,stripe,[&](const ConsoleRegion& r) {
    assert(display::valid(r,80,25) && display::validCells(r,stripe));
    for (u32 i=0;i<r.width*r.height;++i) { out->cells[80*r.y+i]=display::vga(stripe[i]); }
    if (r.final) { out->cursor=r.cursor==ConsoleHidden ? 2000 : r.cursor; }
    return S_OK;
  });
  assert(rc==S_OK);
}
static void sizes() {
  TerminalModel a{},b{};
  for (u32 width=1;width<=3;++width) {
    assert(terminal_model_init(&a,width,2));
    terminal_model_codepoint(&a,0x4f60);
    assert(a.column==(width==1 ? 1u : 2u) && a.line==0);
    terminal_model_codepoint(&a,'\b');
    assert(!a.column && a.cells[0][width-1].codepoint==' ');
  }
  assert(terminal_model_init(&a,3,2));
  terminal_model_write(&a,(const u8*)"ab",2);
  terminal_model_codepoint(&a,0x4f60);
  assert(terminal_model_prepare(a,b,4,2) && b.used==1 && b.column==4 &&
         b.cells[0][2].codepoint==0x4f60 && terminal_continuation(b.cells[0][3]));
  terminal_model_release(&b);
  terminal_model_codepoint(&a,'\b');
  terminal_model_codepoint(&a,'\b');
  assert(a.line==0 && a.column==1 && a.cells[0][1].codepoint==' ');
  assert(terminal_model_init(&a,120,35));
  for (u32 i=0;i<200;++i) { terminal_model_write(&a,(const u8*)"ok\n",3); }
  terminal_model_scroll(&a,27);
  assert(!terminal_model_prepare(a,b,160,50,[](u32)->void*{ return nullptr; }));
  assert(!b.cells.data && a.columns==120 && a.scroll==27);
  assert(terminal_model_prepare(a,b,160,50) && b.used==128 && b.scroll==12 && b.cells[0][0].codepoint=='o');
  terminal_model_release(&a);
  assert(terminal_model_prepare(b,a,240,100));
  assert(!terminal_model_init(&a,241,100) && !terminal_model_init(&a,240,101) && a.columns==240);
  TerminalCell stripe[ConsoleCellBudget];
  ConsoleView v{sizeof(v),ConsoleVersion,240,100,1,1,1};
  u32 count=0;
  assert(console_view_draw(a,terminal_model_cursor(&a),v,stripe,[&](const ConsoleRegion& r) {
    assert(display::valid(r,240,100) && display::validCells(r,stripe));
    return ++count==2 ? S_CHANGED : S_OK;
  })==S_CHANGED && count==2);
  terminal_model_release(&a); terminal_model_release(&b);
}
static TerminalModel other_model;
static void writeText(TerminalModel* m,const char* text) {
  terminal_model_write(m,(const u8*)text,(u32)strlen(text));
}
static bool splitInput(TerminalModel* m,const char* text) {
  auto prepare=[](TerminalModel* t) {
    terminal_model_init(t,80,25);
    for (int i=0;i<140;i++) writeText(t,"past\n");
    writeText(t,"abc");
    terminal_model_scroll(t,3);
  };
  prepare(&other_model);
  writeText(&other_model,text);
  VgaSnapshot expected,actual;
  capture(&other_model,terminal_model_cursor(&other_model),&expected);
  for (u32 i=0;i<=strlen(text);i++) {
    prepare(m);
    terminal_model_write(m,(const u8*)text,i);
    writeText(m,text+i);
    capture(m,terminal_model_cursor(m),&actual);
    if (memcmp(m->cells.data,other_model.cells.data,m->columns*TERMINAL_HISTORY*sizeof(TerminalCell)) || memcmp(&expected,&actual,sizeof(actual))) return false;
  }
  return true;
}
static int terminal_model_selftest(TerminalModel *m) {
#define REQUIRE_MODEL(test) \
  do {                      \
    if (!(test))            \
      return __LINE__;      \
  } while (0)
  const char* sequences[]={"\033[H","\033[2;3H","\033[A","\033[2B","\033[3C","\033[D",
    "\033[2JZ","\033[K","\033[2K","\033[?25l","\033[?25h","\xe4\xbd\033[H!",
    "\033[20z!","\033[12345A!","\033[1;2;3;4;5;6;7;8;9H!","\033[000000000000000000000000000000002J!"};
  for (auto s:sequences) REQUIRE_MODEL(splitInput(m,s));
  REQUIRE_MODEL(m->cells[m->line][0].codepoint=='a' && m->cells[m->line][3].codepoint=='!');
  terminal_model_init(m,8,3);
  writeText(m,"old\nabc\ndef\nghi\033[2;2H\033[2");
  REQUIRE_MODEL(m->cells[2][1].codepoint=='e');
  writeText(m,"JZ");
  REQUIRE_MODEL(m->cells[0][0].codepoint=='o' && m->cells[1][0].codepoint==' ' &&
      m->cells[2][1].codepoint=='Z' && m->cells[3][0].codepoint==' ');
  writeText(m,"\033[999A\033[999D1234\033[2D\033[K");
  REQUIRE_MODEL(m->line==1 && m->column==2 && m->cells[1][1].codepoint=='2' && m->cells[1][2].codepoint==' ');
  writeText(m,"\033[2K\033[999B\033[999C!");
  REQUIRE_MODEL(m->cells[1][0].codepoint==' ' && m->line==3 && m->column==8);
  writeText(m,"x\033[H\033[?25l");
  REQUIRE_MODEL(m->line==2 && m->cells[4][0].codepoint=='x' &&
                terminal_model_visible(m,terminal_model_cursor(m),0).cursor==m->columns);
  writeText(m,"\033[?25h");
  REQUIRE_MODEL(terminal_model_visible(m,terminal_model_cursor(m),0).cursor==0);
  const u8 palette[]={0,4,2,6,1,5,3,7};
  for (u32 i=0;i<16;i++) {
    char seq[32];
    snprintf(seq,sizeof(seq),"\033[%u;%umX",i<8 ? i+30 : i+82,i<8 ? 40+i : 92+i);
    REQUIRE_MODEL(splitInput(m,seq));
    const auto cell=m->cells[m->line][3];
    REQUIRE_MODEL(cell.foreground==palette[i%8]+(i&8) && cell.background==palette[i%8]+(i&8));
    REQUIRE_MODEL(display::vga(cell)==('X' | (cell.foreground<<8) | (cell.background<<12)));
  }
  REQUIRE_MODEL(splitInput(m,"\033[31mA\033[92mB\033[0mC"));
  terminal_model_init(m,80,25);
  writeText(m,"\n\033[31mA\033[92mB\033[0mC");
  for (u32 i=0;i<24;i++) writeText(m,"\n");
  REQUIRE_MODEL(terminal_model_row(m,0)==1 && display::vga(m->cells[1][0])==0x0441 &&
                display::vga(m->cells[1][1])==0x0a42 && display::vga(m->cells[1][2])==0x0743);
  writeText(m,"\033[34;41m\xe4\xbd\xa0\033[39mD\033[49mE\033[31;38;5;32mF");
  const auto* row=m->cells[m->line];
  REQUIRE_MODEL(display::vga(row[0])==0x413f && display::vga(row[1])==0x4120 &&
                display::vga(row[2])==0x4744 && display::vga(row[3])==0x0745 &&
                display::vga(row[4])==0x0746);
  writeText(m,"\033[44m\033[2K");
  REQUIRE_MODEL(display::vga(row[0])==0x1720 && display::vga(row[79])==0x1720);
  writeText(m,"\033[42m\033[2J\033[m");
  REQUIRE_MODEL(display::vga(m->cells[1][0])==0x2720 && m->colors.background==0);
  terminal_model_init(m, 8, 3);
  terminal_model_write(m, (const u8 *)"abc\rX\tZ", 7);
  REQUIRE_MODEL(m->cells[0][0].codepoint == 'X' && m->cells[0][4].codepoint == 'Z');
  terminal_model_write(m, (const u8 *)"\n\xe4\xbd", 3);
  REQUIRE_MODEL(m->need == 1 && m->column == 0);
  terminal_model_write(m, (const u8 *)"\xa0\xe5\xa5\xbd", 4);
  REQUIRE_MODEL(m->cells[1][0].codepoint == 0x4f60 && m->cells[1][2].codepoint == 0x597d &&
                m->column == 4);
  terminal_model_write(m, (const u8 *)"\b!", 2);
  REQUIRE_MODEL(m->column == 3 && m->cells[1][2].codepoint == '!' &&
                m->cells[1][4].codepoint == ' ');
  terminal_model_write(m, (const u8 *)"\rQ", 2);
  REQUIRE_MODEL(m->cells[1][0].codepoint == 'Q' && m->cells[1][1].codepoint == ' ' &&
                m->cells[1][2].codepoint == '!');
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
  terminal_model_init(m,80,25);
  REQUIRE_MODEL(m->columns == 80 && m->rows == 25 && m->column <= 80);
  terminal_model_init(m, 80, 25);
  sizes();
  VgaSnapshot frame, second;
  terminal_model_write(m,(const u8*)"\xe4\xbd\xa0!",4);
  for (int i=0;i<26;i++) terminal_model_codepoint(m,'\n');
  terminal_model_scroll(m,2);
  const auto cursor=terminal_model_cursor(m);
  const auto visible=terminal_model_visible(m,cursor,0);
  REQUIRE_MODEL(visible.cells==m->cells[0] && visible.cells[0].codepoint==0x4f60);
  const auto snapshot=*m;
  capture(m,cursor,&frame);
  capture(m,cursor,&second);
  REQUIRE_MODEL(!memcmp(&frame,&second,sizeof(frame)) && !memcmp(m,&snapshot,sizeof(*m)));
  REQUIRE_MODEL(frame.cells[0]==(0x0700 | '?') && frame.cells[1]==(0x0700 | ' ') && frame.cells[2]==(0x0700 | '!') && frame.cursor==24*80);
  terminal_model_scroll(m,-2);
  capture(m,cursor,&second);
  REQUIRE_MODEL(second.cells[0]==(0x0700 | ' '));
  terminal_model_scroll(m,2);
  capture(m,cursor,&second);
  REQUIRE_MODEL(!memcmp(&frame,&second,sizeof(frame)) && !memcmp(m,&snapshot,sizeof(*m)));
  terminal_model_scroll(m,-2);
  for (int i=0;i<79;i++) terminal_model_codepoint(m,'x');
  capture(m,terminal_model_cursor(m),&frame);
  REQUIRE_MODEL(frame.cursor==1999);
  terminal_model_codepoint(m,'!');
  capture(m,terminal_model_cursor(m),&frame);
  REQUIRE_MODEL(frame.cells[1999]==(0x0700 | '!') && frame.cursor==2000);
  /* Normal layout, anchored history, pinned live input and ring eviction. */
  terminal_model_init(m, 80, 25);
  TerminalEditView v = {};
  terminal_model_write(m, (const u8 *)"hello\n$ ", 8);
  capture(m, terminal_model_cursor(m), &frame);
  REQUIRE_MODEL(frame.cursor == 82 && frame.cells[80]==(0x0700 | '$') && frame.cells[24 * 80]==(0x0700 | ' '));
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
  capture(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cells[24 * 80]==(0x0700 | '$') && frame.cells[24 * 80 + 2]==(0x0700 | 'd'));
  REQUIRE_MODEL(frame.cursor == 24 * 80 + 7 && frame.cells[0]==(0x0700 | m->cells[top][0].codepoint));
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
  capture(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cursor == 24 * 80 && frame.cells[24 * 80]==(0x0700 | ' '));
  /* A wrapped input pins the caret row, even when it is not the last model row. */
  m->scroll = 0; v.active = 0;
  e.bytes = 170; e.cursor = 90;
  for (u32 i = 0; i < e.bytes; i++) e.text[i] = 'a' + i / 80;
  terminal_edit_apply(m, &v, &e);
  terminal_model_scroll(m, 23);
  capture(m, terminal_edit_cursor(m,&v), &frame);
  REQUIRE_MODEL(frame.cursor == 24 * 80 + 10 && frame.cells[24 * 80]==(0x0700 | 'b'));
  e.action = 2; e.bytes = e.cursor = 7;
  terminal_edit_apply(m, &v, &e);
  REQUIRE_MODEL(!m->scroll && m->used == 1);
#undef REQUIRE_MODEL
  return 0;
}

static TerminalModel model;
static void framebuffer() {
  fb::Mode m{sizeof(m),1,0x17a,32,0,1280,800,5120,{8,16},{8,8},{8,0},
             0xffc18000,4096000,4096000};
  assert(fb::valid(m));
  ++m.physical; m.mapped+=4096;
  assert(!fb::valid(m));
  m.physical=0xe0000001;
  assert(fb::valid(m));
  struct Entry { u32 base,base_hi,length,length_hi,type,attributes; };
  Entry map[]={{0xe0000000,0,1,0,1,1}};
  assert(!fb::isolated(m,map,1));
  map[0].type=2;
  assert(fb::isolated(m,map,1));
  m.pitch=5376; m.span=4300800; m.mapped=4300800;
  assert(!fb::valid(m));
  m.height=800; m.pitch=5242; m.physical=0xffc002c0;
  m.span=4193600; m.mapped=4194304;
  assert(fb::valid(m));
  m.physical=0xe00002c1; m.mapped+=4096;
  assert(!fb::valid(m));
  m={sizeof(m),1,1,32,0,641,401,2571,{8,16},{8,8},{8,0},0xe0000003,2571*401,0};
  m.mapped=(m.span+3+4095)&~4095u;
  assert(fb::valid(m));
  m.green.shift=15; assert(!fb::valid(m)); m.green.shift=8;
  m.pitch=2563; assert(!fb::valid(m)); m.pitch=2571;
  static u8 data[1100000],reference[1100000],font[2048];
  memset(data,0xcd,sizeof(data)); memset(reference,0xcd,sizeof(reference));
  font['A'*16]=0x81;
  static fb::Raster r,full;
  r.init(m,data+3,font); full.init(m,reference+3,font);
  const u32 n=m.columns()*m.rows();
  for (u32 i=0;i<n;++i) { assert(r.put(i,0x0720)==512); }
  assert(!r.put(0,0x0720));
  assert(r.put(0,0x9c41)==512);
  assert(data[3]==0x55 && data[5]==255 && data[7]==255 && data[9]==0x55);
  assert(r.move(0)==512 && r.move(n-1)==1024 && r.move(~0u)==512);
  for (u32 pos=0;pos<n;++pos) {
    const bool corner=(pos<80 || pos>=n-80) && (pos%80==0 || pos%80==79);
    if (corner) { r.put(pos,0x9c41); }
    full.put(pos,corner ? 0x9c41 : 0x0720);
  }
  assert(!memcmp(data,reference,sizeof(data)) && data[2]==0xcd && data[3+m.span]==0xcd);
  for (u32 y=0;y<m.height;++y) {
    for (u32 x=m.width*4;x<m.pitch;++x) { assert(data[3+y*m.pitch+x]==0xcd); }
  }
  assert(data[3+400*m.pitch]==0 && data[3+640*4]==0);
  r.invalidate();
  assert(r.put(0,0x9c41)==512);
  // One character per row changes on a sparse scroll. Moving the whole
  // screen would touch every pixel and also require reading device memory.
  static u8 screen[4096000];
  m={sizeof(m),1,1,32,0,1280,800,5120,{8,16},{8,8},{8,0},0xfd000000,4096000,4096000};
  r.init(m,screen,font);
  u32 first=0,scroll=0;
  for (u32 i=0;i<8000;++i) { first+=r.put(i,i%160 ? 0x0720 : 0x0741+i/160%2); }
  for (u32 i=0;i<8000;++i) { scroll+=r.put(i,i%160 ? 0x0720 : 0x0741+(1+i/160)%2); }
  assert(first==4096000 && scroll==25600 && r.put(1,0x0741)==512);
}
int main(void) {
  framebuffer();
  int failed = terminal_model_selftest(&model);
  if (failed) {
    printf("TERMINAL MODEL FAIL line=%d\n", failed);
    return 1;
  }
  puts("TERMINAL MODEL PASS");
  return 0;
}
