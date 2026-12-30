#include "../platform/include/terminal_sdk.h"
#include "../platform/include/replacement.h"
#include "editor_history.h"
#include "../platform/include/line_edit.h"
#include "../commands/shell_commands.h"

namespace editor {
using namespace pavonis::terminal;
enum class Mode : u8 { Body, Help, Search, Goto, Quit, SaveAs, Overwrite };
static Document doc;
static History history;
static Result newline(u32 p) {
  return history.change(doc,p,0,(const u8*)(doc.crlf?"\r\n":"\n"),doc.crlf?2:1,Action::Single);
}
static u8 storage[Limit];
static Screen screen;
static Mode mode;
static LineEditor input,query;
static char path[FILE_V2_PATH_BYTES];
static int file;
static FileStatV2 version;
static bool first=true,highlight=false;
static const char* message;
static u32 caretX,caretY;

struct Bar {
  char bytes[TerminalMaxColumns+1]{};
  u32 used=0;
  void put(const char* s) {
    while (*s && used<doc.columns) { bytes[used++]=*s++; }
  }
  void number(u32 n) {
    if (n>=10) { number(n/10); }
    if (used<doc.columns) { bytes[used++]=(char)('0'+n%10); }
  }
};
static char target[sizeof(path)],notice[TerminalMaxColumns+1];
static bool finish=false,ensureNewline=false,stale=false,unconfirmed=false;
static bool dirty() { return unconfirmed || history.dirty(); }

static int writeSpan(int stage,u32 offset,const u8* p,u32 count) {
  while (count) {
    int n=FileWriteAtV2(stage,offset,p,count>FILE_V2_IO_MAX?FILE_V2_IO_MAX:count);
    if (n<=0) { return n?n:S_IO; }
    p+=n; offset+=(u32)n; count-=(u32)n;
  }
  return S_OK;
}
static int publish(int expected,const FileStatV2& observed) {
  int stage=pavonis::replacement::stage(FS_AT_CWD,target,expected,observed);
  if (stage<0) { return stage; }
  int rc=writeSpan(stage,0,doc.data,doc.gap);
  const u32 tail=doc.size-doc.gap;
  if (rc>=0) { rc=writeSpan(stage,doc.gap,doc.data+Limit-tail,tail); }
  CommitInfoV2 result{};
  if (rc>=0) { rc=FilePublishV2(stage,&result); }
  if (rc>=0) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (getenv("PAVONIS_TEST_EDIT_COMMIT")) { Log("EDIT COMMIT ARM\n"); Yield(100); }
#endif
    rc=FileCommitV2(stage,&result);
    if (rc==S_CHANGED) { Close(stage); return rc; }
    if (rc<0 || !result.durable) {
      unconfirmed=true;
      Close(stage);
      return S_IO;
    }
    // Reopen while the published stage still pins its version.
    int current=0;
    FileStatV2 now{};
    stale=pavonis::replacement::observe(FS_AT_CWD,target,current,now)<0 || !current ||
          now.mount_id!=result.mount_id || now.object_key!=result.object_key || now.change!=result.change;
    if (!stale) {
      if (file>0) { Close(file); }
      file=current; version=now;
    } else if (current>0) { Close(current); }
    memcpy(path,target,strlen(target)+1);
    unconfirmed=false;
    history.mark();
    Bar bar;
    bar.put("Wrote "); bar.number(doc.size); bar.put(" bytes");
    if (stale) { bar.put(" (file changed again)"); }
    memcpy(notice,bar.bytes,bar.used+1);
    message=notice;
  }
  Close(stage);
  return rc;
}
static bool save(bool confirm,bool exiting) {
  history.stop(); mode=Mode::Body;
  const bool same=streq(target,path);
  if (same && !confirm && !dirty() && file>0) {
    message="No changes"; return !exiting;
  }
  if (same && !confirm && stale) { finish=exiting; mode=Mode::Overwrite; return true; }
  int temporary=0,rc=S_OK;
  FileStatV2 other{};
  if (!same || confirm) {
    rc=pavonis::replacement::observe(FS_AT_CWD,target,temporary,other);
    if (rc>=0 && temporary && !confirm) {
      Close(temporary); finish=exiting; mode=Mode::Overwrite; return true;
    }
  }
  const auto& observed=same && !confirm?version:other;
  if (rc>=0 && observed.readonly) { rc=S_READONLY; }
  if (rc>=0 && ensureNewline && doc.size && doc.at(doc.size-1)!='\n') {
    u32 caret=doc.pos,top=doc.top;
    auto result=newline(doc.size);
    if (result==Result::Ok) {
      doc.move(caret); doc.top=top; history.current->after=doc.pos;
    } else { rc=result==Result::Full?S_FILETOOLARGE:S_NOMEM; }
  }
  if (rc>=0) { rc=publish(same && !confirm?file:temporary,observed); }
  if (temporary>0) { Close(temporary); }
  if (rc>=0) { return !exiting; }
  if (rc==S_CHANGED || rc==S_EXISTS) { finish=exiting; mode=Mode::Overwrite; }
  else if (rc==S_READONLY) { message="Read only - use Ctrl+O to save as"; }
  else if (unconfirmed && rc==S_IO) { message="Published, disk commit not confirmed"; }
  else { message=StatusText(rc); }
  return true;
}
static bool saveCurrent(bool exiting) {
  memcpy(target,path,strlen(path)+1);
  return save(false,exiting);
}
static int expand(char* dest,const char* name) {
  if (!*name) { return S_INVALID; }
  const bool home=name[0]=='~' && (!name[1] || name[1]=='/');
  if (home) { ++name; }
  const u32 n=strlen(name),prefix=home?10:0;
  if (n+prefix>=FILE_V2_PATH_BYTES) { return S_NAMETOOLONG; }
  if (home) { memcpy(dest,"/home/user",prefix); }
  memcpy(dest+prefix,name,n+1);
  return S_OK;
}
static int readFile() {
  int observed=pavonis::replacement::observe(FS_AT_CWD,path,file,version);
  if (observed<0) { return observed; }
  if (!file) {
    char parent[sizeof(path)];
    u32 n=strlen(path);
    if (path[n-1]=='/') { return S_NOTDIR; }
    while (n && path[n-1]!='/') { --n; }
    memcpy(parent,path,n); parent[n]=0;
    int dir=OpenAtV2(FS_AT_CWD,n?parent:".",FS_LOOKUP,OPEN_DIRECTORY);
    if (dir<0) { return dir; }
    FileStatV2 st{};
    int rc=FileGetStatV2(dir,&st);
    Close(dir);
    if (rc<0 || st.readonly) { return rc<0?rc:S_READONLY; }
    file=0;
  } else {
    if (version.length>Limit) { return S_FILETOOLARGE; }
  }
  u32 n=0;
  while (n<version.length) {
    u32 count=(u32)version.length-n;
    int got=FileReadAtV2(file,n,storage+n,count>65536?65536:count);
    if (got<0) { return got; }
    if (!got) { break; }
    n+=(u32)got;
  }
  doc.load(storage,n);
  ensureNewline=!file || (n && storage[n-1]=='\n');
  return S_OK;
}
static bool parseLine(const char* p,int& n) {
  bool negative=*p=='-';
  if (negative) { ++p; }
  if (!*p) { return false; }
  n=0;
  while (*p) {
    if (*p<'0' || *p>'9') { return false; }
    if (n<10000000) { n=n*10+*p-'0'; }
    ++p;
  }
  if (negative) { n=-n; }
  return true;
}
static void prompt(Mode m,const char* text="") {
  mode=m;
  line_set(&input,text);
}
static void search(bool reverse) {
  if (!query.length) { message="No previous search"; return; }
  auto found=doc.find(query.text,query.length,reverse);
  highlight=found!=Match::Missing;
  message=found==Match::Only?"Only occurrence":found==Match::Missing?"Not found":
          found==Match::Wrapped?"Search wrapped":"Match";
}
static void status() {
  Bar bar;
  if (mode==Mode::Search || mode==Mode::Goto || mode==Mode::SaveAs) {
    bar.put(mode==Mode::SaveAs?"Save as: ":mode==Mode::Search?"Search: ":"Go to line: ");
    const u32 room=doc.columns-bar.used-1;
    const u32 left=input.cursor>room?input.cursor-room:0;
    caretY=doc.bodyRows; caretX=bar.used+input.cursor-left;
    bar.put(input.text+left);
  } else if (mode==Mode::Help) { bar.put("Help   Press any key to return"); }
  else if (mode==Mode::Quit) { bar.put("* Save changes? Y/N  ^C Cancel"); }
  else if (mode==Mode::Overwrite) { bar.put(dirty()?"* ":""); bar.put("File exists or changed. Overwrite? Y/N  ^C Cancel"); }
  else if (message) {
    if (dirty()) { bar.put("* "); }
    bar.put(message);
  }
  else {
    const u32 n=strlen(path);
    bar.put(path+(n>22?n-22:0));
    if (dirty()) { bar.put(" *"); }
    bar.put("  line "); bar.number(doc.line); bar.put("/"); bar.number(doc.lines);
    bar.put(" col "); bar.number(doc.column(doc.start(doc.pos),doc.pos)+1);
    if (doc.crlf) { bar.put(" CRLF"); }
    if (version.readonly) { bar.put(" Read only"); }
    if (first) { bar.put("  ^G Help  ^X Exit"); }
  }
  screen.move(doc.bodyRows,0); screen.colors(0,7);
  while (bar.used<doc.columns) { bar.bytes[bar.used++]=' '; }
  screen.text(bar.bytes,doc.columns); screen.reset();
}
static int draw() {
  if (screen.width()<16 || screen.height()<3) {
    screen.clear(); screen.cursor(false); screen.move(0,0);
    const char msg[]="Need 16x3";
    screen.text(msg,screen.width()<sizeof(msg)-1 ? screen.width() : sizeof(msg)-1);
    return screen.flush();
  }
  screen.cursor(false); screen.reset();
  u32 p=doc.top;
  const char* help=shell_command("edit")->details;
  for (u32 y=0;y<doc.bodyRows;y++) {
    screen.move(y,0);
    char row[TerminalMaxColumns];
    memset(row,' ',doc.columns);
    u32 x=0,from=doc.columns,to=doc.columns;
    if (mode==Mode::Help) {
      while (*help && *help!='\n' && x<doc.columns) { row[x++]=*help++; }
      if (*help=='\n') { ++help; }
    } else if (p<=doc.size) {
      while (x<doc.columns) {
        auto g=doc.glyph(p,x);
        if (x+g.width>doc.columns) { break; }
        if (p==doc.pos) { caretY=y; caretX=x; }
        if (p==doc.size) { ++p; break; }
        if (!g.width) { p+=g.bytes; break; }
        if (highlight && p>=doc.pos && p<doc.pos+query.length) {
          if (from==doc.columns) { from=x; }
          to=x+g.width;
        }
        row[x]=g.first;
        if (g.width>1) { row[x+1]=g.second; }
        x+=g.width; p+=g.bytes;
      }
    }
    screen.text(row,from);
    if (from<doc.columns) {
      screen.colors(15,1); screen.text(row+from,to-from); screen.reset();
      screen.text(row+to,doc.columns-to);
    }
  }
  status();
  screen.move(caretY,caretX); screen.cursor(mode!=Mode::Help);
  return screen.flush();
}
static void answer(Event e) {
  if (e.key==Key::Enter) {
    if (mode==Mode::Search) {
      if (input.length) { query=input; }
      search(false);
    } else {
      int n;
      if (parseLine(input.text,n)) { doc.jump(n); doc.reveal(true); }
      else { message="Invalid line"; }
    }
    mode=Mode::Body;
  } else if (e.key==Key::Text && e.value>=32 && e.value<127) {
    char c=(char)e.value;
    line_insert(&input,&c,1);
  } else { line_key(&input,e.key==Key::Backspace?8:(int)e.value); }
}
static bool navigate(Event e,u32 ctrl);
static bool handle(Event e) {
  if (e.key==Key::Resume || e.key==Key::Resize) {
    if (e.key==Key::Resume) { screen.pushScreen(); }
    doc.layout(screen.width(),screen.height());
    return true;
  }
  if (screen.width()<16 || screen.height()<3) {
    return dirty() || e.key!=Key::Ctrl || e.value!=24;
  }
  first=false; message=nullptr; highlight=false;
  const u32 ctrl=e.key==Key::Ctrl?e.value:0;
  if (mode==Mode::Help) { mode=Mode::Body; return true; }
  if (ctrl==3) {
    history.stop();
    message=mode==Mode::Body?"Use Ctrl+X to exit":"Canceled";
    mode=Mode::Body; return true;
  }
  if (mode==Mode::Quit || mode==Mode::Overwrite) {
    if (e.key!=Key::Text) { return true; }
    const bool quitting=mode==Mode::Quit;
    if (e.value=='n' || e.value=='N') { mode=Mode::Body; return !quitting; }
    if (e.value=='y' || e.value=='Y') { return quitting?saveCurrent(true):save(true,finish); }
    return true;
  }
  if (mode==Mode::SaveAs && e.key==Key::Enter) {
    mode=Mode::Body;
    int rc=expand(target,input.text);
    if (rc<0) { message=StatusText(rc); return true; }
    return save(false,false);
  }
  if (mode==Mode::SaveAs && ctrl==21) { line_set(&input,""); return true; }
  if (mode!=Mode::Body) { answer(e); return true; }
  const u32 alt=e.key==Key::Alt?e.value&255:0;
  Result result=Result::Ok;
  if (ctrl==11 || alt=='6') { result=history.grab(doc,ctrl==11); }
  else if (ctrl==21) { result=history.change(doc,doc.pos,0,history.clip,history.clipped,Action::Single); }
  else if (alt=='u' || alt=='e') {
    if (!history.undo(doc,alt=='e')) { message="Nothing to undo or redo"; }
  } else if (e.key==Key::Backspace) {
    const auto a=doc.previous(doc.pos);
    result=history.change(doc,a,doc.pos-a,nullptr,0,Action::Backspace);
  } else if (ctrl==4 || e.key==Key::Delete) {
    result=history.change(doc,doc.pos,doc.glyph(doc.pos).bytes,nullptr,0,Action::Delete);
  } else if (e.key==Key::Text || e.key==Key::Enter) {
    const u8 ch=(u8)e.value;
    if (e.key==Key::Enter) { result=newline(doc.pos); }
    else if (ch==9 || (ch>=32 && ch<127)) { result=history.change(doc,doc.pos,0,&ch,1,Action::Type); }
  } else {
    history.stop();
    if (ctrl==19) { return saveCurrent(false); }
    if (ctrl==15) { prompt(Mode::SaveAs,path); return true; }
    if (ctrl==24 && dirty()) { mode=Mode::Quit; return true; }
    return navigate(e,ctrl);
  }
  if (result==Result::Memory) { message="Out of memory"; }
  if (result==Result::Full) { message="8 MiB limit"; }
  return true;
}
static bool navigate(Event e,u32 ctrl) {
  const u32 page=doc.bodyRows>2 ? doc.bodyRows-2 : 1;
  switch (e.key) {
    case Key::Left: doc.move(doc.previous(doc.pos)); break;
    case Key::Right: doc.move(doc.pos+doc.glyph(doc.pos).bytes); break;
    case Key::Home: doc.move(doc.start(doc.pos)); break;
    case Key::End: doc.move(doc.end(doc.pos)); break;
    case Key::Up: doc.step(-1); break;
    case Key::Down: doc.step(1); break;
    case Key::PageUp: doc.step(-(int)page); break;
    case Key::PageDown: doc.step((int)page); break;
    case Key::Alt:
      switch (e.value&255) {
        case '\\': doc.jump(1); doc.reveal(true); break;
        case '/': doc.jump(-1); doc.reveal(true); break;
        case 'g': prompt(Mode::Goto); break;
        case 'w': case 'q': search((e.value&255)=='q'); break;
      }
      break;
    case Key::Ctrl:
      if (ctrl==24) { return false; }
      if (ctrl==7) { mode=Mode::Help; }
      if (ctrl==23) { prompt(Mode::Search); }
      break;
    default: break;
  }
  doc.reveal();
  return true;
}
static int run(const StartupInfo& args) {
  const auto argv=(const char* const*)args.argv;
  u32 i=1;
  int line=1;
  if (i<args.argc && argv[i][0]=='+' && !parseLine(argv[i++]+1,line)) { return S_INVALID; }
  if (i<args.argc && streq(argv[i],"--")) { ++i; }
  if (i+1!=args.argc) { return S_INVALID; }
  int rc=expand(path,argv[i]);
  if (rc<0) { return rc; }
  rc=screen.enter(args.in,args.out,true);
  if (rc<0) { return rc; }
  rc=readFile();
  if (rc>=0) {
    doc.jump(line); doc.layout(screen.width(),screen.height()); doc.reveal(true);
    screen.pushScreen();
    for (;;) {
      rc=draw();
      if (rc<0 && rc!=S_CHANGED) { break; }
      Event e{};
      rc=screen.next(e);
      if (rc<0 || !handle(e)) { break; }
    }
    screen.reset(); screen.clear(); screen.move(0,0); screen.flush();
  }
  history.clear();
  if (file>0) { Close(file); }
  int cleanup=screen.leave();
  return rc<0?rc:cleanup;
}
}
int main() {
  const auto* args=StartupVector();
  if (!args) { return 2; }
  const int rc=editor::run(*args);
  if (rc>=0) { return 0; }
  const char* why=rc==S_INVALID?"usage: edit [+line] [--] FILE":StatusText(rc);
  StreamWriteAll(args->err,"edit: ",6);
  StreamWriteAll(args->err,why,strlen(why));
  StreamWriteAll(args->err,"\n",1);
  return 1;
}
