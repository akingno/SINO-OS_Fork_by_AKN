#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../user/platform/services/conhost/terminal_edit_model.h"
#include "../../user/platform/include/line_edit.h"
static TerminalModel m;static TerminalEditView v;
static void background_output() {
  terminal_model_init(&m,80,25);
  TerminalEdit f{};
  terminal_edit_write(&m,&v,(const u8*)"one\ntwo\n",8);
  assert(!terminal_edit_flush(&m,&v,&f,false) && m.used==3 && m.column==0);
  LineEditor editor{};
  line_set(&editor,"cat no");
  line_key(&editor,331); line_key(&editor,331);
  auto preview=[&]() {
    memcpy(f.text,"$ ",2); memcpy(f.text+2,editor.text,editor.length);
    f.bytes=2+editor.length; f.cursor=2+editor.cursor;
    assert(terminal_edit_flush(&m,&v,&f,true));
  };
  preview();
  // A layout change reads the saved ring directly, in physical row order.
  assert(m.saved[0][0].codepoint=='o' && m.saved[1][0].codepoint=='t' &&
         m.saved[2][0].codepoint==' ');
  terminal_edit_write(&m,&v,(const u8*)"[1] ",4);
  terminal_edit_write(&m,&v,(const u8*)"done\n",5);
  assert(!v.active && m.column==0 && m.line==3);
  assert(terminal_edit_flush(&m,&v,&f,false));
  assert(!terminal_edit_flush(&m,&v,&f,false));
  const auto caret=terminal_edit_cursor(&m,&v);
  assert(caret.line==3 && caret.column==6 && m.cells[3][6].codepoint=='n');
  assert(!strcmp(editor.text,"cat no") && line_insert(&editor,"x",1)==1);
  preview();
  assert(!strcmp(editor.text,"cat xno") && m.used==4);
  const char* rows[]={"one","two","[1] done","$ cat xno"};
  for (u32 y=0;y<4;y++) for (u32 x=0;x<m.columns;x++)
    assert(m.cells[y][x].codepoint==(u32)(x<strlen(rows[y]) ? rows[y][x] : ' '));
  v={};
}
static void restore_cells() {
  terminal_model_init(&m,8,3);
  const char partial[]="first\n\033[31msecond\nthird\033[H\033[2";
  terminal_model_write(&m,(const u8*)partial,sizeof(partial)-1);
  TerminalEdit overlay{};
  memset(overlay.text,'x',19); overlay.cursor=overlay.bytes=19;
  terminal_edit_apply(&m,&v,&overlay);
  assert(m.cells[1][0].foreground==7);
  terminal_edit_write(&m,&v,(const u8*)"K!",2);
  assert(m.cells[0][0].codepoint=='!' && m.cells[0][1].codepoint==' ' &&
         m.cells[1][0].codepoint=='s' && m.cells[2][0].codepoint=='t' && m.below==2 &&
         m.cells[0][0].foreground==4 && m.cells[1][0].foreground==4);
  v={};
  assert(m.cells.stride==8 && m.saved.stride==8);
  static_assert(sizeof(m)<124*1024 && sizeof(v)<34*1024);
  terminal_model_init(&m,80,25);
  for (u32 i=0;i<135;i++) terminal_model_write(&m,(const u8*)"x\n",2);
  terminal_model_write(&m,(const u8*)"\xe4\xbd",2);
  terminal_model_write(&m,(const u8*)"\xa0\r",2);
  terminal_model_scroll(&m,23);
  const u32 top=terminal_model_row(&m,0);
  auto* row=m.cells[m.line];
  assert(row[0].codepoint==0x4f60 && !row[0].attributes);
  for (int i=1;i<2;i++)
    assert(!row[i].codepoint && row[i].attributes==TERMINAL_CELL_CONTINUATION);
  for (u32 i=0;i<m.columns;++i) { assert(row[i].foreground==7 && !row[i].background); }
  row[0].foreground=2; row[1].background=4; // distinct data to catch partial copies
  TerminalCell original[80];
  memcpy(original,row,sizeof(original));
  TerminalEdit f{};
  f.bytes=f.cursor=1; f.text[0]='A';
  terminal_edit_apply(&m,&v,&f);
  assert(row[0].codepoint=='A' && row[1].codepoint==' ' && row[2].codepoint==' ');
  for (int i=0;i<3;i++) assert(row[i].foreground==7 && !row[i].background && !row[i].attributes);
  terminal_edit_restore(&m,&v);
  assert(!memcmp(original,row,sizeof(original)) && top==terminal_model_row(&m,0));
  v={};
  terminal_model_write(&m,(const u8*)"\xf0\x9f",2);
  terminal_edit_apply(&m,&v,&f);
  terminal_edit_write(&m,&v,(const u8*)"\x98\x80",2);
  assert(row[0].codepoint==0x1f600 && !m.need && m.column==2);
  v={};
}
static void handoff() {
  terminal_model_init(&m,80,25);
  const char old[]="\033[?25l\033[31mA\033[3";
  terminal_edit_write(&m,&v,(const u8*)old,sizeof(old)-1);
  assert(m.hidden && m.csi.state);
  terminal_edit_handoff(&m,&v);
  terminal_edit_write(&m,&v,(const u8*)"ok",2);
  assert(!m.hidden && !m.csi.state && m.cells[0][0].foreground==4);
  assert(m.cells[0][1].codepoint=='o' && m.cells[0][1].foreground==7 &&
         m.cells[0][2].codepoint=='k' && terminal_model_visible(&m,terminal_model_cursor(&m),0).cursor==3);
  terminal_edit_write(&m,&v,(const u8*)"\xe4",1);
  terminal_edit_handoff(&m,&v);
  assert(!m.need && !v.need);
}
static void prompt_after_cancel() {
  v={};
  terminal_model_init(&m,80,25);
  const char cancel[]="\033[31mcanceled!\n\033[0m";
  terminal_edit_write(&m,&v,(const u8*)cancel,sizeof(cancel)-1);
  assert(m.cells[1][9].foreground==4);
  TerminalEdit f{};
  memcpy(f.text,"pvsh:~ $ ",9);
  f.cursor=f.bytes=9;
  f.runs=1;
  f.styles[0]={9,10,0};
  terminal_edit_apply(&m,&v,&f);
  assert(m.cells[0][0].foreground==4 && m.cells[1][0].foreground==10);
  assert(m.cells[1][9].foreground==7 && m.cells[1][9].codepoint==' ');
  f.styles[0].background=7;
  terminal_edit_apply(&m,&v,&f);
  assert(m.cells[1][9].foreground==0 && m.cells[1][9].background==7);
  v={};
}
static void positions() {
  for (unsigned i=0;i<5;i++) {
    terminal_model_init(&m,80,25);
    if (i<=2) {
      const unsigned row=i==0?0:i==1?24:3;
      m.below=row; m.used=row+1;
      m.cells[row][4]=terminal_cell(&m,'X');
    } else if (i==3) { terminal_model_codepoint(&m,'A'); }
    terminal_edit_handoff(&m,&v);
    assert(m.line==(i==0?1u:i==1?25u:i==2?4u:0u));
    if (i<3) { assert(m.cells[m.line-1][4].codepoint=='X'); }
    assert(m.column==(i==3?1u:0u));
  }
}
int main(void){positions();handoff();prompt_after_cancel();background_output();restore_cells();terminal_model_init(&m,8,3);TerminalEdit f={0};
 memcpy(f.text,"$ ab你cd",9);f.bytes=9;f.cursor=4;
 terminal_edit_apply(&m,&v,&f);assert(v.active&&v.caret_line==0&&v.caret_column==4);assert(m.line==0 && m.column==8);
 memcpy(f.text,"$ a",3);f.bytes=f.cursor=3;terminal_edit_apply(&m,&v,&f);assert(m.line==0&&m.column==3&&m.used==1);
 f.action=1;terminal_edit_apply(&m,&v,&f);assert(!v.active&&m.line==1&&m.used==2);
 f.action=2;terminal_edit_apply(&m,&v,&f);assert(v.active&&m.line==0&&m.used==1);
 f.action=1;terminal_edit_apply(&m,&v,&f);
 for(int i=0;i<150;i++)terminal_model_codepoint(&m,'\n');
 f.action=0;f.bytes=f.cursor=30;memset(f.text,'x',30);terminal_edit_apply(&m,&v,&f);
 f.bytes=f.cursor=1;terminal_edit_apply(&m,&v,&f);assert(m.used<=128&&v.active);
 static_assert(sizeof(TerminalEditV3)==1436,"versioned edit ABI");
 f.bytes=f.cursor=1151;memset(f.text,'x',f.bytes);terminal_edit_apply(&m,&v,&f);
 assert(m.used<=128&&v.active);
 puts("LINE MODEL PASS");return 0;}
