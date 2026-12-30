#pragma once
#include "output.h"
#include "status_text.h"

namespace pavonis::terminal {
struct Native {
  static int current() { return TerminalCurrent(); }
  static int stream(int h,StreamInfo& info) { return QueryStreamInfo(h,&info); }
  static int info(int h,TerminalInfo& v) {
    return TerminalCall(TERM_FOREGROUND_INFO,h,&v,sizeof(v),0,0);
  }
  static int mode(int h,u32 flags,u32 epoch) {
    return TerminalCall(TERM_FOREGROUND_MODE,h,nullptr,0,flags,epoch);
  }
  static int send(int h,const void* data,u32 size,u32 layout,u32 epoch) {
    return TerminalCall(TERM_WRITE,h,(void*)data,size,layout,epoch);
  }
  static int event(int h,TerminalEvent& e) { return TerminalNextEvent(h,&e); }
  static int wait(int h) { return TerminalWaitInput(h,0); }
};

enum class Key : u8 { Text, Left, Right, Up, Down, Backspace, Enter, Eof, Resize, Other, Closed, Resume, Home, End, PageUp, PageDown, Delete, Ctrl, Alt };
struct Event { Key key; u32 value, width, height; };

template<class Device=Native>
class Session {
  int terminal=0, out=0;
  TerminalInfo saved{};
  u32 w=0, h=0;
  bool active=false, eof=false;
  u32 requested=0;
  u8 storage[4096];
  Output batch;

  int owner(TerminalInfo& now) const {
    if (!active) { return S_CLOSED; }
    int rc=Device::info(terminal,now);
    if (rc<0) { return rc; }
    if (now.closed) { return S_CLOSED; }
    return now.foreground==saved.foreground && now.input_epoch==saved.input_epoch ? S_OK : S_CHANGED;
  }
  int deliver(u32 layout) {
    return batch.flushWith([&](int handle,const void* data,u32 size) {
      return Device::send(handle,data,size,layout,saved.input_epoch);
    });
  }
  int append(const char* p,u32 n) {
    if (!active) { return S_CLOSED; }
    if (n>=sizeof(storage)-batch.used) {
      int rc=flush();
      if (rc<0) { return rc; }
    }
    return batch.write(p,n);
  }
  static char* decimal(char* p,u32 n) {
    char digits[10]; u32 count=0;
    do { digits[count++]=(char)('0'+n%10); n/=10; } while (n);
    while (count) *p++=digits[--count];
    return p;
  }
public:
  Session()=default;
  Session(const Session&)=delete;
  Session& operator=(const Session&)=delete;
  u32 width() const { return w; }
  u32 height() const { return h; }
  int enter(int input,int output,bool capture=false) {
    if (active) { return S_BUSY; }
    terminal=Device::current();
    if (terminal<=0) { return terminal ? terminal : S_BADHANDLE; }
    StreamInfo in{},dst{};
    int rc=Device::stream(input,in);
    if (rc<0) { return rc; }
    rc=Device::stream(output,dst);
    if (rc<0) { return rc; }
    if (in.type!=STREAM_TERMINAL || dst.type!=STREAM_TERMINAL ||
        !(in.mode&STREAM_MODE_READ) || !(dst.mode&STREAM_MODE_WRITE)) return S_DENIED;
    rc=Device::info(terminal,saved);
    if (rc<0) { return rc; }
    if (saved.closed) { return S_CLOSED; }
    if (saved.size!=sizeof(saved) || saved.version!=2 || !saved.foreground || !saved.layout || !terminal_dimensions(saved.width,saved.height)) { return S_INVALID; }
    requested=TERM_PROCESSED|TERM_ORDERED|(capture ? TERM_CAPTURE : 0);
    rc=Device::mode(terminal,requested,saved.input_epoch);
    if (rc<0) { return rc; }
    active=true; eof=false; w=saved.width; h=saved.height; out=output;
    batch.bind(out,storage,sizeof(storage));
    reset();
    cursor(true);
    rc=flush();
    if (rc<0) { leave(); }
    return rc;
  }
  int flush() {
    if (batch.error) { return batch.error; }
    TerminalInfo now{};
    int rc=owner(now);
    if (!rc) { rc=now.layout==saved.layout ? deliver(saved.layout) : S_CHANGED; }
    if (rc==S_CHANGED) { batch.bind(out,storage,sizeof(storage)); }
    return rc;
  }
  int leave() {
    if (!active) { return S_OK; }
    TerminalInfo now{};
    int rc=owner(now);
    active=false;
    if (rc<0) { return rc; }
    // Discard unfinished drawing and use a fresh buffer even after an I/O error.
    const int first=batch.error;
    batch.bind(out,storage,sizeof(storage));
    const char cleanup[]="\033[0m\033[?25h";
    batch.write(cleanup,sizeof(cleanup)-1);
    rc=deliver(now.layout);
    const int restored=Device::mode(terminal,saved.mode,saved.input_epoch);
    return first<0 ? first : rc<0 ? rc : restored;
  }
  int move(u32 row,u32 column) {
    if (row>=h || column>=w) { return S_INVALID; }
    char seq[24]={'\033','['};
    char* p=decimal(seq+2,row+1); *p++=';';
    p=decimal(p,column+1); *p++='H';
    return append(seq,(u32)(p-seq));
  }
  int cursor(bool show) { return append(show ? "\033[?25h" : "\033[?25l",6); }
  int clear() { return append("\033[2J",4); }
  int pushScreen() {
    if (!active) { return S_CLOSED; }
    int rc=move(h-1,0);
    for (u32 i=0;i<h && rc>=0;i++) { rc=append("\n",1); }
    return rc<0 ? rc : move(0,0);
  }
  int clearLine() { return append("\033[2K",4); }
  int reset() { return append("\033[0m",4); }
  // Indices are the OS palette, not ANSI parameter numbers.
  int colors(u32 fg,u32 bg) {
    if (fg>15 || bg>7) { return S_INVALID; }
    static constexpr u8 ansi[]={0,4,2,6,1,5,3,7};
    char seq[]="\033[30;40m";
    if (fg>=8) seq[2]='9';
    seq[3]+=(char)ansi[fg%8]; seq[6]+=(char)ansi[bg];
    return append(seq,sizeof(seq)-1);
  }
  int text(const char* p,u32 size) {
    if (!p && size) { return S_INVALID; }
    for (u32 i=0;i<size;i++) {
      const u8 c=(u8)p[i];
      const char ch=c<32 || c==127 ? '?' : (char)c;
      int rc=append(&ch,1);
      if (rc<0) { return rc; }
    }
    return active ? S_OK : S_CLOSED;
  }
  int text(const char* p) { return p ? text(p,strlen(p)) : S_INVALID; }
  int next(Event& result) {
    result={Key::Closed,0,0,0};
    if (!active || eof) { return S_CLOSED; }
    int rc=flush();
    // A stop can also land between drawing and next(). Only a kernel
    // resume record may renew the epoch, never an ordinary ownership check.
    bool changed=rc==S_CHANGED;
    if (changed) {
      TerminalInfo now{};
      if (owner(now)==S_OK && now.layout!=saved.layout) { changed=false; }
    }
    if (rc<0 && rc!=S_CHANGED) { return rc; }
    for (;;) {
      TerminalEvent e{};
      rc=Device::event(terminal,e);
      if (changed && (rc==S_AGAIN || (rc==S_OK && e.type!=TERM_RESUME))) { return S_CHANGED; }
      if (rc==S_AGAIN) {
        rc=Device::wait(terminal);
        if (rc<0) { return rc; }
        continue;
      }
      if (rc<0) { return rc; }
      result={Key::Other,e.value,0,0};
      switch (e.type) {
        case TERM_TEXT:
          result.key=e.value==8 || e.value==127 ? Key::Backspace :
                     e.value=='\n' || e.value=='\r' ? Key::Enter : Key::Text;
          break;
        case TERM_KEY:
          switch(e.value) {
            case 327: result.key=Key::Home; break;
            case 335: result.key=Key::End; break;
            case 329: result.key=Key::PageUp; break;
            case 337: result.key=Key::PageDown; break;
            case 339: result.key=Key::Delete; break;
            default:
              if ((e.value&0xff00)==0x400) { result.key=Key::Alt; }
              else if (e.value>=1 && e.value<=26) { result.key=Key::Ctrl; }
              break;
            case 331: result.key=Key::Left; break;
            case 333: result.key=Key::Right; break;
            case 328: result.key=Key::Up; break;
            case 336: result.key=Key::Down; break;
            case 8: result.key=Key::Backspace; break;
          }
          break;
        case TERM_RESUME: {
          TerminalInfo now{};
          rc=Device::info(terminal,now);
          if (rc<0) { return rc; }
          if (now.foreground!=saved.foreground || now.input_epoch!=e.value ||
              now.mode!=requested) { return S_CHANGED; }
          saved.input_epoch=e.value;
          saved.layout=now.layout;
          batch.bind(out,storage,sizeof(storage));
          w=now.width; h=now.height;
          result={Key::Resume,0,w,h};
          break;
        }
        case TERM_RESIZE:
          if (e.value<=saved.layout) { continue; }
          saved.layout=e.value;
          batch.bind(out,storage,sizeof(storage));
          w=e.width; h=e.height;
          result={Key::Resize,0,w,h}; break;
        case TERM_EOF: result.key=Key::Eof; eof=true; break;
        case TERM_HANGUP: result.key=Key::Closed; return S_CLOSED;
      }
      return S_OK;
    }
  }
};
using Screen=Session<>;
}
