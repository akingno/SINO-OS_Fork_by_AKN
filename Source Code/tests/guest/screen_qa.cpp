#include "terminal_sdk.h"

int main() {
  const auto* args=StartupVector();
  if (!args) { return 2; }
  pavonis::terminal::Screen screen;
  const bool capture=getenv("CAPTURE")!=nullptr;
  int rc=screen.enter(args->in,args->out,capture);
  if (rc<0) {
    const char message[]="screen: foreground terminal input and output required\n";
    StreamWriteAll(args->err,message,sizeof(message)-1);
    return 1;
  }
  using pavonis::terminal::Key;
  if (capture) { screen.pushScreen(); }
  u32 row=1, column=1, count=0;
  char trace[24]{};
  for (;;) {
    screen.reset();
    screen.clear();
    screen.colors(12,1);
    screen.move(0,0);
    screen.text("SDK ready ");
    screen.text(trace,count);
    screen.move(row,column);
    screen.text("@");
    screen.cursor(false);
    pavonis::terminal::Event event{};
    rc=screen.next(event);
    if (rc==S_OK && event.key==Key::Text && (event.value=='f' || event.value=='n')) {
      // Bypass leave and deliberately strand the decoder inside a CSI.
      const char tail[]="\033[4;1H\033[3";
      if (StreamWriteAll(args->out,tail,sizeof(tail)-1)<0) { return 2; }
      if (event.value=='f') { __asm__ volatile("ud2"); }
      return 0;
    }
    if (rc<0 || event.key==Key::Eof || (event.key==Key::Text && event.value=='q')) break;
    if (capture && event.key==Key::Text && event.value=='s') {
      screen.move(24,0); screen.text("STUCK"); screen.move(0,1); screen.flush();
      for (;;) { __asm__ volatile("pause"); }
    }
    char mark='?';
    switch (event.key) {
      case Key::Ctrl: mark=(char)('A'+event.value-1); break;
      case Key::Alt: mark=(char)(event.value&255); break;
      case Key::Resume: mark='+'; break;
      case Key::Left: if (column) --column; mark='L'; break;
      case Key::Right: if (column+1<screen.width()) ++column; mark='R'; break;
      case Key::Up: if (row) --row; mark='U'; break;
      case Key::Down: if (row+1<screen.height()) ++row; mark='D'; break;
      case Key::Backspace: mark='B'; break;
      case Key::Text: mark=(char)event.value; break;
      case Key::Resize: row=column=0; mark='S'; break;
      default: break;
    }
    if (count<sizeof(trace)) trace[count++]=mark;
  }
  screen.move(3,0);
  screen.text("SDK done");
  screen.move(4,0);
  const int sent=screen.flush();
  const int leave=screen.leave();
  return rc<0 || sent<0 || leave<0 || screen.leave()!=S_OK ? 1 : 0;
}
