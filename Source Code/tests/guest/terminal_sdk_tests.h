#pragma once
#include "terminal_sdk.h"
#include "terminal_model.h"
namespace screen_tests {
using namespace sino::terminal;
struct Sink : Native {
  static inline int failure, modes, sent, writes;
  static inline u32 epoch, flags;
  static inline u8 data[4096];
  static void init(int f) { failure=f; modes=sent=writes=0; epoch=1; flags=7; }
  static int current() { return failure==1 ? S_NOTFOUND : 1; }
  static int stream(int handle,StreamInfo& s) {
    s.type=handle==3 ? STREAM_FILE : STREAM_TERMINAL;
    s.mode=handle==1 ? STREAM_MODE_READ : STREAM_MODE_WRITE;
    return S_OK;
  }
  static int info(int,TerminalInfo& t) {
    if (failure==2) { return S_DENIED; }
    t={sizeof(t),1,80,25,flags,42,0,epoch};
    if (failure==5) t.height=0;
    return S_OK;
  }
  static int mode(int,u32 value,u32 generation) {
    if (generation!=epoch) { return S_CHANGED; }
    if (failure==3) { return S_BUSY; }
    ++modes; flags=value; return S_OK;
  }
  static int send(int,const void* p,u32 n) {
    ++writes;
    if (failure==4 && writes==2) { return S_IO; }
    if (n>2) { n=2; }
    if (sent+(int)n>(int)sizeof(data)) { return S_LIMIT; }
    memcpy(data+sent,p,n);
    sent+=(int)n;
    return (int)n;
  }
};
static void exercise() {
  static TerminalModel m;
  Session<Sink> s;
  const int expected[]={0,S_NOTFOUND,S_DENIED,S_BUSY,S_IO,S_INVALID};
  for (int i=1;i<=5;i++) {
    Sink::init(i);
    check(s.enter(1,2)==expected[i] && !s.leave() && Sink::flags==7,"SDK entry rollback");
    check(i==4 ? Sink::modes==2 && Sink::sent==12 : !Sink::modes && !Sink::sent,"SDK no premature output");
  }
  Sink::init(0);
  check(s.enter(3,2)==S_DENIED && s.enter(1,3)==S_DENIED && !Sink::modes && !Sink::sent,"SDK redirected stream");
  check(!s.enter(1,2) && s.width()==80 && s.height()==25 && s.enter(1,2)==S_BUSY,"SDK enter once");
  check(s.move(25,0)==S_INVALID && s.move(0,80)==S_INVALID && s.colors(16,0)==S_INVALID &&
        s.colors(1,8)==S_INVALID && !s.clear(),"SDK bounds");
  check(!s.move(0,0) && !s.text("abc") && !s.cursor(false) && !s.flush(),"SDK short write");
  const char first[]="\033[0m\033[?25h\033[2J\033[1;1Habc\033[?25l";
  check(Sink::sent==(int)sizeof(first)-1,"SDK byte count");
  for (u32 i=0;i<sizeof(first)-1;i++) check(Sink::data[i]==(u8)first[i],"SDK no replay");
  check(!s.move(0,79) && !s.text("X") && !s.move(24,0) && !s.text("Y") &&
        !s.move(24,79) && !s.colors(12,1) && !s.text("Z") &&
        !s.move(3,0) && !s.clearLine() && !s.text("\033[2J") && !s.flush(),"SDK draw");
  terminal_model_init(&m,80,25);
  terminal_model_write(&m,Sink::data,Sink::sent);
  check(m.cells[0][0].codepoint=='a' && m.cells[0][79].codepoint=='X' &&
        m.cells[24][0].codepoint=='Y' && m.cells[24][79].codepoint=='Z' &&
        m.cells[24][79].foreground==12 && m.cells[24][79].background==1 &&
        m.hidden && m.cells[3][0].codepoint=='?' && m.cells[3][3].codepoint=='J',"SDK model");
  check(!s.leave() && !s.leave() && Sink::modes==2 && Sink::flags==7,"SDK leave twice");
  check(!s.enter(1,2),"SDK reenter");
  const int sent=Sink::sent;
  ++Sink::epoch;
  check(s.leave()==S_CHANGED && !s.leave() && Sink::sent==sent && Sink::modes==3,"SDK stale owner");
}
static int child(int t,const CliInfo& cli,bool close) {
  Screen screen;
  TerminalInfo before{}, after{};
  check(!TerminalGetInfo(t,&before) && Native::mode(t,TERM_PROCESSED,before.input_epoch+1)==S_CHANGED,
        "guard stale epoch");
  check(!screen.enter(cli.in,cli.out),"real SDK enter");
  Event event{};
  if (close) {
    check(screen.next(event)==S_CLOSED,"closed wait");
    return 0;
  }
  const Key keys[]={Key::Text,Key::Left,Key::Text,Key::Backspace,Key::Resize,Key::Eof};
  for (auto key:keys) {
    check(!screen.next(event) && event.key==key,"ordered SDK input");
    if (key==Key::Resize) { check(screen.width()==90 && screen.height()==27,"resize updates SDK"); }
  }
  check(screen.next(event)==S_CLOSED && !screen.leave() && !screen.leave() &&
        !TerminalGetInfo(t,&after) && after.mode==before.mode,"EOF and restore");
  return 0;
}
static void live() {
  for (int close=0;close<2;close++) {
    const int control=TerminalCreate(80,25);
    const int process=start(close?"sdk-close":"sdk-input",control);
    check(control>0 && process>0,"SDK session");
    int n; u32 begin=StreamTicks();
    while ((n=TerminalDrain(control,bytes,10))==S_AGAIN && StreamTicks()-begin<200) { Yield(1); }
    check(n==10,"SDK ready");
    Yield(3);
    ProcessCompletion pending{};
    check(GetProcessResult(process,&pending)==S_AGAIN,"SDK waiting");
    if (close) {
      check(!Close(control),"close SDK session");
      done(process,PROCESS_CANCELED);
      continue;
    }
    check(!TerminalFeed(control,TERM_TEXT,"a",1,0) &&
          !TerminalFeed(control,TERM_KEY,nullptr,0,331) &&
          !TerminalFeed(control,TERM_TEXT,"b\b",2,0) &&
          !TerminalFeed(control,TERM_RESIZE,nullptr,0,(90u<<16)|27) &&
          !TerminalFeed(control,TERM_EOF,nullptr,0,0),"SDK mixed feed");
    done(process,PROCESS_EXITED);
    check(!Close(control),"close SDK control");
  }
}
}
