#pragma once
#include "../../user/platform/include/terminal_sdk.h"
#include "../../user/platform/services/conhost/terminal_model.h"
namespace screen_tests {
using namespace pavonis::terminal;
struct Sink : Native {
  static inline int failure, modes, sent, writes;
  static inline u32 epoch, flags, layout;
  static inline u8 data[4096];
  static void init(int f) { failure=f; modes=sent=writes=0; epoch=layout=1; flags=7; }
  static int current() { return failure==1 ? S_NOTFOUND : 1; }
  static int stream(int handle,StreamInfo& s) {
    s.type=handle==3 ? STREAM_FILE : STREAM_TERMINAL;
    s.mode=handle==1 ? STREAM_MODE_READ : STREAM_MODE_WRITE;
    return S_OK;
  }
  static int info(int,TerminalInfo& t) {
    if (failure==2) { return S_DENIED; }
    t={sizeof(t),2,layout==1 ? 80u : 90u,25,flags,42,0,epoch,layout};
    if (failure==5) t.height=0;
    return S_OK;
  }
  static int event(int,TerminalEvent& e) {
    e={TERM_RESIZE,layout,90,25};
    return S_OK;
  }
  static int mode(int,u32 value,u32 generation) {
    if (generation!=epoch) { return S_CHANGED; }
    if (failure==3) { return S_BUSY; }
    ++modes; flags=value; return S_OK;
  }
  static int send(int,const void* p,u32 n,u32,u32) {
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
  const int beforeResize=Sink::sent;
  check(!s.text("discard"),"SDK pending drawing");
  ++Sink::layout;
  Event resize{};
  check(!s.next(resize) && resize.key==Key::Resize && s.width()==90 &&
        Sink::sent==beforeResize,"SDK drops stale drawing before resize");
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
// The controller deliberately does not drain until the shell and its jobs
// have exited. This forces old and new output to coexist even on fast hosts.
static int outputRoot(int t,int out,bool full) {
  const char* modes[]={"fragment","bg-byte","fragment"};
  for (u32 i=0;i<(full?1u:3u);++i) {
    const char* arg=full?"flood":modes[i];
    u32 offset=0,pid=0;
    ProcessCreateSpec spec{};
    spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
    spec.image_directory=StartDirectory(); spec.path=(u32)"boot/termtest.xqtb";
    spec.job=PROCESS_NEW_JOB; spec.out=out;
    spec.argc=1; spec.argv=(u32)arg; spec.argv_bytes=strlen(arg)+1; spec.offsets=(u32)&offset;
    const int handle=CreateProcess(&spec,&pid);
    check(handle>0,"create queued output job");
    ProcessCompletion result{};
    if (i!=1) { check(!ContinueJob(pid,PROCESS_FOREGROUND),"foreground output"); }
    else { check(!ContinueJob(pid,0),"background output"); }
    check(!WaitJob(handle,&result,300) && result.reason==PROCESS_EXITED && !result.code &&
          !Close(handle),"finish queued job");
    if (!full && i!=1) { check(call(TERM_WRITE,t,"ok",2,0,0)==2,"write after handoff"); }
  }
  return 0;
}
static void boundaries() {
  for (int run=0;run<3;run++) {
    const int control=TerminalCreate(80,25);
    const int process=start(run==0?"output-full":"output-order",control);
    check(control>0 && process>0,"output session");
    done(process,PROCESS_EXITED);
    auto drain=[&]() { return call(TERM_DRAIN,control,large,sizeof(large),TERM_DISPLAY,0); };
    if (!run) {
      check(drain()==(int)sizeof(large),"retain full queue");
      for (u32 i=0;i<sizeof(large);++i) { check(large[i]==(u8)i,"full data"); }
      check(drain()==S_CHANGED,"trailing display boundary");
    } else if (run==1) {
      const char* parts[]={"\033[3","okB\033[3","ok"};
      for (u32 i=0;i<3;i++) {
        const int n=drain();
        check(n==(int)strlen(parts[i]),"ordered display length");
        for (int j=0;j<n;j++) { check(large[j]==(u8)parts[i][j],"ordered display bytes"); }
        if (i<2) { check(drain()==S_CHANGED,"separate foreground output"); }
      }
    } else {
      check(TerminalDrain(control,large,sizeof(large))==11,"legacy byte drain");
    }
    check(drain()==S_AGAIN && !Close(control),"no stale boundary");
  }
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
          !TerminalResize(control,1,90,27) &&
          !TerminalFeed(control,TERM_EOF,nullptr,0,0),"SDK mixed feed");
    done(process,PROCESS_EXITED);
    check(!Close(control),"close SDK control");
  }
}
}
